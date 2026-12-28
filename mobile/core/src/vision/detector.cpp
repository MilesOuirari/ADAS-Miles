#include "miles/detector.hpp"
#include "miles/log.hpp"
#include "miles/net.hpp"
#include "miles/road.hpp"
#include "facing.hpp"
#include "letterbox.hpp"
#include "users.hpp"
#include "yolox.hpp"
#include <algorithm>
#include <string>
#include <unistd.h>

namespace miles {
namespace {

constexpr int kLargestSide = 2048;

/// A plain YOLOX gives its numbers as nine maps: box, any object and kinds for steps of 8, 16 and 32 pixels.
struct Field { int box = -1, object = -1, kind = -1; };

/// The users network gives eleven: box, score and face for each step, and two for traffic lights.
struct UsersField { int box = -1, score = -1, face = -1; };

/// A network for road users and how to read its answer.
struct Eye {
    Net   net;
    Field fields[3];
    UsersField users_fields[users::kFields];
    int   light_box = -1, light_score = -1;
    bool  knows_more = false;              // the users network
    int   width = 0, height = 0;           // of the network input
    std::vector<float> list;               // the maps as yolox::decode wants them

    bool open(const std::string& path, int threads, Chip highest = Chip::NPU) {
        if (!net.open(path, threads, highest)) return false;
        if (describe()) return true;
        logError("detector: neither a YOLOX model with COCO classes nor the users network, with a fixed input size");
        return false;
    }

    /// Position of the map `name` if it has the size of a field of this step, else -1.
    int find(const std::string& name, int step, int values) const {
        const int i = net.output(name);
        if (i < 0) return -1;
        const NetMap& m = net.outputs()[static_cast<size_t>(i)];
        return m.rows == height / step && m.columns == width / step && m.channels == values ? i : -1;
    }

    /// The model must be a YOLOX or the users network, with fixed input size.
    bool describe() {
        knows_more = false;
        if (net.inputs().size() != 1) return false;
        const NetMap& in = net.inputs()[0];
        for (int side : {in.rows, in.columns}) if (side < 32 || side > kLargestSide || side % 32) return false;
        if (in.channels != 3) return false;
        height = in.rows;
        width = in.columns;
        if (net.outputs().size() == 11) return knows_more = describeUsers();
        if (net.outputs().size() != 9) return false;
        int step = 8;
        for (Field& f : fields) {
            const auto find = [&](const char* name, int values) { return this->find(name + std::to_string(step), step, values); };
            f = {find("box", 4), find("object", 1), find("kind", yolox::kValues - 5)};
            if (f.box < 0 || f.object < 0 || f.kind < 0) return false;
            step *= 2;
        }
        list.resize(static_cast<size_t>(yolox::cells(width, height) * yolox::kValues));
        return true;
    }

    bool describeUsers() {
        int step = 8;
        for (UsersField& f : users_fields) {
            const std::string s = std::to_string(step);
            f = {find("box" + s, step, users::kBox), find("score" + s, step, users::kScore), find("face" + s, step, users::kFace)};
            if (f.box < 0 || f.score < 0 || f.face < 0) return false;
            step *= 2;
        }
        light_box = find("light_box", 8, users::kBox);
        light_score = find("light_score", 8, users::kLight);
        return light_box >= 0 && light_score >= 0;
    }

    users::Map map(int i) const {
        const NetMap& m = net.outputs()[static_cast<size_t>(i)];
        return {net.out(i), m.rows, m.columns};
    }

    void gather() {
        float* to = list.data();
        for (const Field& f : fields) {
            const float *box = net.out(f.box), *object = net.out(f.object), *kind = net.out(f.kind);
            const NetMap& m = net.outputs()[static_cast<size_t>(f.object)];
            for (int i = 0; i < m.rows * m.columns; ++i) {
                to = std::copy_n(box + 4 * i, 4, to);
                *to++ = object[i];
                to = std::copy_n(kind + (yolox::kValues - 5) * i, yolox::kValues - 5, to);
            }
        }
    }

    /// What the last pass found.
    void read(const yolox::Look& l, std::vector<Detection>& found, std::vector<SeenLight>& seen) {
        if (!knows_more) {
            gather();
            yolox::decode(list.data(), width, height, l, found);
            return;
        }
        users::Maps maps;
        for (int k = 0; k < users::kFields; ++k) {
            maps.box[k] = map(users_fields[k].box);
            maps.score[k] = map(users_fields[k].score);
            maps.face[k] = map(users_fields[k].face);
        }
        maps.light_box = map(light_box);
        maps.light_score = map(light_score);
        users::decode(maps, l, found);
        users::decodeLights(maps, l, seen);
        users::suppressLights(seen);
    }
};

/// "x.tflite" for "x_large.tflite" if it is there, else nothing.
std::string smaller(const std::string& path) {
    const std::string ending = "_large.tflite";
    if (path.size() <= ending.size() || path.compare(path.size() - ending.size(), ending.size(), ending) != 0) return {};
    const std::string small = path.substr(0, path.size() - ending.size()) + ".tflite";
    return access(small.c_str(), R_OK) == 0 ? small : std::string();
}

} // namespace

struct Detector::Impl {
    Eye   eye;
    Eye   helper;                          // open only while it is needed
    std::string helper_path;
    int   threads = 1;
    bool  ready = false, blind = false;
    Letterbox letterbox;
    std::vector<Detection> crop;
    std::vector<SeenLight> lights, crop_lights;
    Net   closer;                          // one road user, enlarged
    int   most_closer = 0;                 // how many per picture
    unsigned round = 0;

    /// The large network has no file with 8 bits: on the CPU it takes about twenty times as long as the small one, too long for warnings.
    Eye& choose() {
        if (helper_path.empty() || !eye.net.waits()) {
            if (helper.net.loaded()) helper = Eye();
            return eye;
        }
        if (helper.net.loaded() || helper.open(helper_path, threads, Chip::CPU)) return helper;
        helper = Eye();
        helper_path.clear();
        return eye;
    }

    void lookCloser(const Image& image, float gamma, std::vector<Detection>& found) {
        std::vector<bool> done(found.size(), false);
        for (const size_t i : facing::choose(found, most_closer, round++)) {
            const NetMap& in = closer.inputs()[0];
            const Part part = facing::around(found[i].box, image.width(), image.height());
            if (part.width < 4 || part.height < 4 || letterbox.fill(image, part, in.columns, in.rows, gamma, closer.in(0)) <= 0) continue;
            if (!closer.run()) break;
            facing::take(closer.out(0), found[i]);
            done[i] = true;
        }
        const bool dark = gamma < 1;
        for (size_t i = 0; i < found.size(); ++i) {
            const bool clear = done[i] && !(dark && facing::againstLamps(image, found[i]));
            facing::doubt(found[i], clear, dark, image.width());
        }
    }

    /// Returns picture pixels per network pixel, 0 if there is no result.
    float look(Eye& e, const Image& image, const Part& part, bool enlarged, float gamma, std::vector<Detection>& found, std::vector<SeenLight>& seen) {
        yolox::Look l;
        l.part = part;
        l.crop = enlarged;
        l.step = letterbox.fill(image, part, e.width, e.height, gamma, e.net.in(0));
        found.clear();
        seen.clear();
        if (l.step <= 0) return 0;
        if (!e.net.run()) { blind = true; return 0; }
        e.read(l, found, seen);
        yolox::suppress(found);
        return l.step;
    }
};

Detector::Detector() : impl_(std::make_unique<Impl>()) {}
Detector::~Detector() = default;

bool Detector::load(const std::string& path, int threads) {
    impl_->threads = std::clamp(threads, 1, 8);
    impl_->helper = Eye();
    impl_->helper_path = smaller(path);
    impl_->blind = false;
    return impl_->ready = impl_->eye.open(path, impl_->threads);
}

bool Detector::loadFacing(const std::string& path, int threads, int most) {
    impl_->most_closer = 0;
    if (path.empty()) return false;
    if (!impl_->closer.open(path, std::clamp(threads, 1, 8))) return false;
    const auto& in = impl_->closer.inputs();
    const auto& out = impl_->closer.outputs();
    if (in.size() != 1 || out.size() != 1 || in[0].channels != 3 || in[0].rows < 32 || in[0].columns != in[0].rows || out[0].size() != facing::kNumbers) {
        logError("detector: not a network for directions");
        return false;
    }
    impl_->most_closer = std::max(0, most);
    return true;
}

bool Detector::loaded() const { return impl_->ready; }
bool Detector::knowsLights() const { return impl_->ready && impl_->eye.knows_more; }
bool Detector::sees() const { return impl_->ready && !impl_->blind; }
const std::vector<SeenLight>& Detector::lights() const { return impl_->lights; }

std::vector<Detection> Detector::run(const Image& image, const Box& road_crop) {
    std::vector<Detection> found;
    impl_->lights.clear();
    const int w = image.width(), h = image.height();
    if (!loaded() || w < 32 || h < 32) return found;
    Eye& eye = impl_->choose();
    impl_->blind = false;
    const bool twice = road_crop.width() > 0 && road_crop.height() > 0;
    const float horizon = twice ? (road_crop.y0 + road_crop.y1) / 2 : static_cast<float>(h) / 2;
    const Part whole = yolox::wholeView(w, h, eye.width, eye.height, horizon);
    const float gamma = nightGamma(brightness(image, whole));
    impl_->look(eye, image, whole, false, gamma, found, impl_->lights);
    if (twice) {
        const Part part = yolox::enlargedView(road_crop, w, h, eye.width, eye.height);
        const float step = impl_->look(eye, image, part, true, gamma, impl_->crop, impl_->crop_lights);
        yolox::merge(found, impl_->crop, part, step, w, h);
        users::mergeLights(impl_->lights, impl_->crop_lights, part, step, w, h);
    }
    users::checkColours(image, impl_->lights);
    yolox::finish(found, whole, w, h);
    impl_->lookCloser(image, gamma, found);
    return found;
}

Box Detector::roadCrop(const Intrinsics& cam, const CameraPose& pose, float curvature) {
    // 60 m ahead matters most: near cars are large enough in the whole picture.
    constexpr float kAhead = 60.0f;
    const RoadView view{cam, pose, 0.0f};
    const float w = static_cast<float>(cam.width), h = static_cast<float>(cam.height);
    const float side = 0.5f * std::clamp(curvature, -0.01f, 0.01f) * kAhead * kAhead;
    float u = cam.cx, v = cam.cy;
    if (w < 1 || h < 1 || cam.fx <= 0 || !view.toPixel(kAhead, side, pose.height, u, v)) return {};
    // 26 by 15 degrees: neighbouring lanes from 25 m on, and lorries up to their roof.
    const float half_w = 0.23f * cam.fx, up = 0.13f * cam.fy, down = 0.13f * cam.fy;
    const Box b{std::clamp(u - half_w, 0.0f, w), std::clamp(v - up, 0.0f, h),
                std::clamp(u + half_w, 0.0f, w), std::clamp(v + down, 0.0f, h)};
    return b.width() >= 32 && b.height() >= 32 ? b : Box{};
}

} // namespace miles
