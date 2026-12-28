// Road network: what it gets to see, and how its numbers become lines, edges and a vehicle.
#include "../../src/base/net_runner.hpp"
#include "../../src/road/road_net_input.hpp"
#include "../../src/road/road_net_output.hpp"
#include "check.hpp"
#include "miles/road.hpp"
#include <algorithm>
#include <limits>

using namespace miles;
using namespace miles::road_net;

namespace {

/// An upright gray picture stored as the camera of a turned phone would deliver it.
struct Buffer {
    std::vector<uint8_t> y, uv;
    Picture p;
    Buffer(const Intrinsics& cam, int rotation, bool interleaved = false) {
        const bool turned = rotation == 90 || rotation == 270;
        p.cam = cam;
        p.rotation = rotation;
        p.width = turned ? cam.height : cam.width;
        p.height = turned ? cam.width : cam.height;
        p.y_stride = p.width + 16;
        y.assign(static_cast<size_t>(p.y_stride * p.height), 40);
        const int w = p.width / 2, h = p.height / 2;
        uv.assign(static_cast<size_t>(2 * w * h), 128);
        p.y = y.data();
        p.uv_step = interleaved ? 2 : 1;
        p.uv_stride = interleaved ? 2 * w : w;
        p.u = uv.data();
        p.v = interleaved ? p.u + 1 : p.u + w * h;
    }
    uint8_t& at(int u, int v) {
        const int w = p.width, h = p.height;
        const int x = p.rotation == 90 ? v : p.rotation == 180 ? w - 1 - u : p.rotation == 270 ? w - 1 - v : u;
        const int r = p.rotation == 90 ? h - 1 - u : p.rotation == 180 ? h - 1 - v : p.rotation == 270 ? u : v;
        return y[static_cast<size_t>(r * p.y_stride + x)];
    }
    void blob(float u, float v, int half) {
        for (int j = -half; j <= half; ++j)
            for (int i = -half; i <= half; ++i) at(static_cast<int>(std::lround(u)) + i, static_cast<int>(std::lround(v)) + j) = 240;
    }
};

/// Middle of everything bright in a view.
bool bright(const std::vector<uint8_t>& view, float& u, float& v) {
    double su = 0, sv = 0, n = 0;
    for (int r = 0; r < kRows; ++r)
        for (int c = 0; c < kColumns; ++c)
            for (int k = 0; k < 4; ++k)
                if (view[static_cast<size_t>((r * kColumns + c) * kPlanes + k)] > 140) { su += 2 * c + k / 2; sv += 2 * r + k % 2; ++n; }
    if (n == 0) return false;
    u = static_cast<float>(su / n);
    v = static_cast<float>(sv / n);
    return true;
}

void views() {
    // A place on the road is seen where a camera without mounting angles would see it, however the phone is held.
    CameraPose pose;
    pose.pitch = 0.05f; pose.yaw = -0.03f; pose.roll = 0.04f; pose.height = 1.3f;
    for (int rotation : {0, 90, 180, 270}) {
        const Intrinsics cam{1280, 960, 1000, 1000, 639.5f, 479.5f};
        Buffer b(cam, rotation, rotation == 90);
        RoadView road;
        road.cam = cam;
        road.pose = pose;
        float u, v;
        CHECK(road.toPixel(15, 2, 0, u, v));
        b.blob(u, v, 6);
        Seen s;
        CHECK(look(b.p, pose, s));
        CHECK(s.near.size() == kCells * kPlanes && s.wide.size() == kCells * kPlanes);
        CHECK(bright(s.near, u, v));
        NEAR(u, 256 + 910 * 2 / 15.0, 1);
        NEAR(v, 47.6 + 910 * 1.3 / 15.0, 1);
        CHECK(bright(s.wide, u, v));
        NEAR(u, 256 + 455 * 2 / 15.0, 1);
        NEAR(v, 151.8 + 455 * 1.3 / 15.0, 1);
    }

    // Order of the values in a cell: a camera that is the near view itself, so every pixel is taken as it is.
    Buffer same({512, 256, 910, 910, 256, 47.6f}, 0);
    same.at(100, 60) = 10; same.at(100, 61) = 20; same.at(101, 60) = 30; same.at(101, 61) = 50;
    same.uv[static_cast<size_t>(30 * 256 + 50)] = 77;
    same.uv[static_cast<size_t>(256 * 128 + 30 * 256 + 50)] = 99;
    Seen s;
    CHECK(look(same.p, {}, s));
    const uint8_t* cell = s.near.data() + (30 * kColumns + 50) * kPlanes;
    CHECK(cell[0] == 10 && cell[1] == 20 && cell[2] == 30 && cell[3] == 50 && cell[4] == 77 && cell[5] == 99);

    // A camera that sees less: the edge of its picture goes on.
    Buffer narrow({256, 256, 910, 910, 128, 47.6f}, 0);
    for (int v = 0; v < 256; ++v) narrow.at(0, v) = 200;
    CHECK(look(narrow.p, {}, s));
    CHECK(s.near[(30 * kColumns + 5) * kPlanes] == 200);
    CHECK(s.near[(30 * kColumns + 250) * kPlanes] == 40);

    Picture wrong = same.p;
    wrong.y = nullptr;
    CHECK(!look(wrong, {}, s));
    wrong = same.p;
    wrong.rotation = 90;                       // then the camera would have to be 256 x 512
    CHECK(!look(wrong, {}, s));
    wrong = same.p;
    wrong.y_stride = 100;
    CHECK(!look(wrong, {}, s));
    CameraPose lost;
    lost.pitch = std::numeric_limits<float>::quiet_NaN();
    CHECK(!look(same.p, lost, s));
}

/// Time to the older picture for the last of `count` pictures, -1 = none.
double apart(double step, int count) {
    Memory m;
    const Seen* older = nullptr;
    for (int i = 0; i < count; ++i) {
        Seen s;
        s.t = 100 + i * step;
        older = m.add(std::move(s));
    }
    return older ? 100 + (count - 1) * step - older->t : -1;
}

void memory() {
    NEAR(apart(0.05, 20), 0.2, 1e-6);
    NEAR(apart(1 / 30.0, 40), 0.2, 1e-6);
    NEAR(apart(0.01, 100), 0.2, 0.035);        // more pictures than needed: some are dropped
    NEAR(apart(0.1, 3), 0.2, 1e-6);
    NEAR(apart(0.13, 9), 0.26, 0.131);
    CHECK(apart(0.13, 9) > 0.12);
    NEAR(apart(0.3, 5), 0.3, 1e-6);
    CHECK(apart(0.4, 5) < 0);                  // too slow for this network
    CHECK(apart(0.05, 2) < 0);                 // not yet
    Memory m;
    Seen s;
    s.t = 50;
    m.add(std::move(s));
    s = {}; s.t = 50.2;
    CHECK(m.add(std::move(s)) != nullptr);
    s = {}; s.t = 10;                          // another drive
    CHECK(m.add(std::move(s)) == nullptr);
    s = {}; s.t = 50.3;
    CHECK(m.add(std::move(s)) == nullptr);     // nothing of the first drive is left

    std::vector<uint8_t> older(kCells * kPlanes, 1), newer(kCells * kPlanes, 2);
    older[kPlanes + 5] = 7;
    newer[kPlanes] = 9;
    std::vector<float> in(2 * kCells * kPlanes);
    fill(older, newer, in.data());
    CHECK(in[0] == 1 && in[5] == 1 && in[6] == 2 && in[2 * kPlanes + 5] == 7 && in[2 * kPlanes + 6] == 9 && in.back() == 2);
}

/// Numbers as the network gives them for a road that bends to the right.
struct Output {
    std::vector<float> lanes = std::vector<float>(528, std::log(0.1f)), chances = std::vector<float>(8, 3.0f), edges = std::vector<float>(264, std::log(0.2f)),
                       leads = std::vector<float>(144), lead_chances = std::vector<float>(3, 2.0f), motion = std::vector<float>(12), ground = std::vector<float>(12);
    static float bend(float x) { return 0.001f * x * x + 5e-6f * x * x * x; }
    Output() {
        for (size_t i = 0; i < 8; i += 2) chances[i] = -3;                     // every second one means something else
        const float at[4] = {-5.4f, -1.8f, 1.7f, 5.2f};
        for (int i = 0; i < kSteps; ++i) {
            for (int k = 0; k < 4; ++k) lanes[static_cast<size_t>(2 * (k * kSteps + i))] = at[k] + bend(stepAt(i));
            for (int k = 0; k < 2; ++k) edges[static_cast<size_t>(2 * (k * kSteps + i))] = (k ? 7.0f : -6.0f) + bend(stepAt(i));
            edges[static_cast<size_t>(2 * (3 * kSteps + i))] = stepAt(i) > 35 ? std::log(2.0f) : std::log(0.3f);     // the right one is lost
        }
        leads[0] = 30; leads[1] = -0.5f; leads[2] = 20; leads[3] = -1;
        leads[72] = std::log(1.5f); leads[73] = std::log(0.2f); leads[74] = std::log(0.6f);
        motion[0] = 25; motion[1] = 0.5f; motion[2] = -0.25f; motion[5] = 0.04f; motion[6] = std::log(0.2f);
        ground[2] = 1.3f;
    }
    Raw raw() const { return {lanes.data(), chances.data(), edges.data(), leads.data(), lead_chances.data(), motion.data(), ground.data()}; }
};

void output() {
    NEAR(stepAt(32), 192, 1e-3);
    NEAR(stepAt(16), 48, 1e-3);
    Output o;
    RoadLook l;
    read(o.raw(), kUsualHeight, 0.2f, l);
    CHECK(l.lanes.valid);
    NEAR(l.lanes.width, 3.5, 0.01);
    NEAR(l.lanes.left.at(0), -1.8, 0.01);
    NEAR(l.lanes.right.at(40), 1.7 + Output::bend(40), 0.02);
    NEAR(l.lanes.left2.at(20), -5.4 + Output::bend(20), 0.02);
    NEAR(l.lanes.curvature, 0.0026, 1e-4);             // positive = right
    NEAR(l.lanes.left.confidence, 0.953, 0.001);
    CHECK(l.lane_sigma[1] > 0.1f && l.lane_sigma[1] < 0.2f);
    CHECK(l.left.points.size() == 39 && l.left.open.size() == 39);     // 4 to 80 m
    NEAR(l.left.points.front().x, 4, 1e-3);
    NEAR(l.left.points[8].y, (-6 + Output::bend(21)) / 1.05, 0.05);       // at 20 m
    CHECK(!l.right.points.empty() && l.right.points.back().x < 33 && l.right.points.back().x > 29);
    CHECK(l.left.confidence > l.right.confidence && l.right.confidence > 0.3f);
    NEAR(l.lead.x, 30, 1e-3); NEAR(l.lead.y, -0.5, 1e-3); NEAR(l.lead.vx, -5, 1e-3); NEAR(l.lead.probability, 0.881, 0.001);
    CHECK(l.lead.sigma_x >= 1.5f && l.lead.sigma_x < 3);
    NEAR(l.motion.speed, 25, 1e-3); NEAR(l.motion.yaw_rate, 0.04, 1e-5);
    NEAR(l.motion.yaw, -0.02, 1e-4); NEAR(l.motion.pitch, 0.01, 1e-4);

    // A lens that is higher than usual makes everything larger; pictures further apart make everything slower.
    RoadLook far;
    read(o.raw(), 1.2f, 0.25f, far);
    const double vehicle = std::sqrt(1.2 * 1.05);
    NEAR(far.lead.x, 30 * vehicle, 1e-2); NEAR(far.lanes.width, 3.5 * 1.26, 0.01); NEAR(far.left.points[8].x, 20, 1e-3);
    NEAR(far.left.points[8].y, 1.2 * (-6 + Output::bend(20 / 1.2f)), 0.05);
    NEAR(far.lead.vx, -5 * vehicle * 0.8, 1e-2); NEAR(far.motion.speed, 25 * vehicle * 0.8, 1e-2); NEAR(far.motion.yaw_rate, 0.032, 1e-5);

    // Nothing to see: nothing is given, also nothing of the look before.
    Output none;
    std::fill(none.chances.begin(), none.chances.end(), -4.0f);
    for (size_t i = 132; i < 264; ++i) none.edges[i] = std::log(5.0f);
    none.lead_chances[0] = -5;
    none.motion[0] = 1;
    read(none.raw(), kUsualHeight, 0.2f, l);
    CHECK(!l.lanes.valid && l.lanes.width == 0 && l.lanes.left.confidence < 0.02f);
    CHECK(l.left.points.empty() && l.right.points.empty() && l.left.confidence == 0);
    CHECK(l.lead.probability < 0.01f);
    CHECK(l.motion.yaw == 0 && l.motion.pitch == 0);   // standing: no direction of movement
}

/// A network that always answers the same.
struct Fake : Runner {
    Output o;
    explicit Fake(int channels) {
        inputs = {{"img", kRows, kColumns, channels}, {"big_img", kRows, kColumns, channels}};
        const std::pair<const char*, int> names[] = {{"lead", 144}, {"lane_lines", 528}, {"lane_lines_prob", 8}, {"road_edges", 264}, {"lead_prob", 3},
                                                     {"pose", 12}, {"road_transform", 12}};
        for (const auto& n : names) outputs.push_back({n.first, 1, 1, n.second});
        steps.assign(outputs.size(), 0);
    }
    bool run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out) override {
        out = {o.leads, o.lanes, o.chances, o.edges, o.lead_chances, o.motion, o.ground};
        if (in[0][0] > 250) out[0][0] = std::numeric_limits<float>::quiet_NaN();
        return true;
    }
};

void whole() {
    int channels = 12;
    replaceRunner([&](const std::string&, Way way, int, const NetHost&, std::string&) -> std::unique_ptr<Runner> {
        return way.chip == Chip::CPU ? std::make_unique<Fake>(channels) : nullptr;
    });
    Buffer b({640, 480, 500, 500, 319.5f, 239.5f}, 0);
    CameraPose pose;
    pose.height = 1.56f;
    pose.valid = true;
    RoadNet net;
    RoadLook l;
    CHECK(!net.loaded() && !net.run(b.p, pose, l));
    CHECK(net.load("road.tflite", 1) && net.loaded());
    b.p.t = 1;
    CHECK(!net.run(b.p, pose, l));                     // one picture is not enough
    b.p.t = 1.2;
    CHECK(net.run(b.p, pose, l));
    NEAR(l.t, 1.2, 1e-9);
    NEAR(l.height, kUsualHeight, 1e-6);                // height not yet known well enough
    for (int i = 2; i < 9; ++i) { b.p.t = 1 + 0.2 * i; CHECK(net.run(b.p, pose, l)); }
    NEAR(l.height, 1.2, 1e-3);                         // lens 1.56 m, assumed 1.3 m
    NEAR(l.lead.x, 30 * std::sqrt(1.26), 0.05);
    pose.valid = false;
    b.p.t = 2.8;
    CHECK(net.run(b.p, pose, l));
    NEAR(l.height, kUsualHeight, 1e-6);
    std::fill(b.y.begin(), b.y.end(), uint8_t{255});
    b.p.t = 3.0;
    CHECK(net.run(b.p, pose, l));                      // white picture is the newer one
    b.p.t = 3.2;
    CHECK(!net.run(b.p, pose, l));                     // the network broke: no result instead of a wrong one
    net.reset();
    b.p.t = 3.4;
    CHECK(!net.run(b.p, pose, l));
    channels = 6;
    CHECK(!net.load("other.tflite", 1) && !net.loaded());
    replaceRunner({});
    CHECK(!net.load("/does/not/exist.tflite", 1));
}

} // namespace

int main() {
    views();
    memory();
    output();
    whole();
    return REPORT();
}
