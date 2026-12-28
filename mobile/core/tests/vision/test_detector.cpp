#include "../../src/base/net_state.hpp"
#include "check.hpp"
#include "miles/detector.hpp"
#include "miles/road.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

using namespace miles;

namespace {

const std::string kFolder = std::string(__FILE__).substr(0, std::string(__FILE__).find_last_of("/\\") + 1);

Image road(int w, int h) {
    Image i;
    const float focal = 0.8f * static_cast<float>(w);
    i.cam = {w, h, focal, focal, static_cast<float>(w) / 2 - 0.5f, static_cast<float>(h) / 2 - 0.5f};
    i.rgb.assign(static_cast<size_t>(w * h * 3), 0);
    return i;
}

/// Colours the test network takes for a car (red and green) or a person (red and blue).
void paint(Image& i, int x, int y, int size, bool person) {
    for (int v = y; v < y + size; ++v) for (int u = x; u < x + size; ++u) {
        uint8_t* p = &i.rgb[static_cast<size_t>((v * i.width() + u) * 3)];
        p[0] = 255;
        p[person ? 2 : 1] = 255;
    }
}

const Detection* near(const std::vector<Detection>& d, float x, float y) {
    for (const Detection& o : d)
        if (std::fabs((o.box.x0 + o.box.x1) / 2 - x) < 3 && std::fabs((o.box.y0 + o.box.y1) / 2 - y) < 3) return &o;
    return nullptr;
}

std::atomic<int>  passes[2][3];                 // [large][chip]
std::atomic<bool> chip_ready{false}, chip_broken{false}, all_broken{false};

/// The test network on a made-up chip.
class OnChip final : public Runner {
public:
    OnChip(std::unique_ptr<Runner> real, bool large, Chip chip) : real_(std::move(real)), large_(large), chip_(chip) {
        inputs = real_->inputs;
        outputs = real_->outputs;
        steps = real_->steps;
    }
    bool run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out) override {
        ++passes[large_][static_cast<size_t>(chip_)];
        return !all_broken && !(chip_ == Chip::NPU && chip_broken) && real_->run(in, out);
    }
private:
    std::unique_ptr<Runner> real_;
    bool large_;
    Chip chip_;
};

/// On the CPU a network for large pictures is much too slow for warnings. The small one stands in while the chip is not there.
void testHelper() {
    char name[] = "/tmp/miles_eyes_XXXXXX";
    const std::string dir = mkdtemp(name), large = dir + "/eyes_large.tflite";
    for (const char* file : {"/eyes.tflite", "/eyes_large.tflite"}) std::filesystem::copy_file(kFolder + "blocks.tflite", dir + file);
    Image i = road(192, 128);
    paint(i, 32, 48, 16, false);
    Detector d;
    const auto right = [&] { return near(d.run(i), 39.5f, 55.5f) != nullptr && d.sees(); };
    const auto open = [](const std::string& path, Way way, int threads, const NetHost& host, std::string& problem) -> std::unique_ptr<Runner> {
        while (way.chip == Chip::NPU && !chip_ready) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        auto real = openLiteRt(path, {}, threads, host, problem);
        if (!real) return nullptr;
        return std::make_unique<OnChip>(std::move(real), path.find("_large") != std::string::npos, way.chip);
    };
    const auto &on_chip = passes[1][static_cast<size_t>(Chip::NPU)], &on_cpu = passes[1][0], &small = passes[0][0];
    replaceRunner(open);

    // Nothing is known about chips, as on a desktop: what was asked for.
    setNetHost({"", dir, "b"});
    CHECK(d.load(large, 1) && right() && on_cpu == 1 && small == 0);

    setNetHost({"/lib", dir, "b"});
    Known cpu, npu;
    cpu.ms = 300;
    npu.way.chip = Chip::NPU;
    npu.ms = 5;
    NetState(large, netHost()).save({cpu, npu});
    NetState(dir + "/eyes.tflite", netHost()).save({cpu, npu});       // could go there too, but must not stand in the way
    CHECK(d.load(large, 1));
    for (int k = 0; k < 5; ++k) CHECK(right());
    CHECK(on_cpu == 1 && small == 5 && on_chip == 0);
    chip_ready = true;
    for (int k = 0; k < 500 && on_chip < 3; ++k) { CHECK(right()); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    const int before = small;
    for (int k = 0; k < 5; ++k) CHECK(right());
    CHECK(on_chip >= 8 && small == before && on_cpu == 1);
    // The chip fails in the middle of the drive: one picture is slow, not all that follow.
    chip_broken = true;
    for (int k = 0; k < 10; ++k) CHECK(right());
    CHECK(on_cpu == 2 && small == before + 9 && passes[0][static_cast<size_t>(Chip::NPU)] == 0);

    // No network answers any more. An empty road looks different.
    CHECK(d.run(road(192, 128)).empty() && d.sees());
    all_broken = true;
    CHECK(d.run(i).empty() && !d.sees());
    all_broken = false;
    CHECK(right());
    replaceRunner({});
    setNetHost({});
    std::filesystem::remove_all(dir);
}

} // namespace

int main() {
    Detector d;
    CHECK(!d.loaded());
    CHECK(d.run(road(192, 128)).empty());                       // not loaded: no result, no crash
    CHECK(!d.load(kFolder + "missing.tflite", 2));
    CHECK(!d.load(kFolder + "test_detector.cpp", 2));           // not a model at all
    CHECK(!d.load(kFolder + "wrong.tflite", 2));                  // a model, but not this kind
    CHECK(!d.loaded());
    CHECK(d.load(kFolder + "blocks.tflite", 2));
    CHECK(d.loaded());

    // The picture is twice the input: one cell is 16 pixels, a box 32.
    Image i = road(192, 128);
    CHECK(d.run(i).empty());
    paint(i, 32, 48, 16, false);
    paint(i, 112, 80, 16, true);
    std::vector<Detection> r = d.run(i);
    CHECK(r.size() == 2);
    const Detection *car = near(r, 39.5f, 55.5f), *person = near(r, 119.5f, 87.5f);
    CHECK(car && car->cls == ObjClass::CAR && !car->from_crop);
    CHECK(person && person->cls == ObjClass::PERSON);
    if (car) { NEAR(car->box.width(), 32, 1.5); CHECK(car->score > 0.8f); }

    // Too small for the whole picture, found in the enlarged view of the road.
    Image far = road(192, 128);
    paint(far, 100, 60, 8, false);
    CHECK(d.run(far).empty());
    r = d.run(far, {52, 36, 148, 100});
    CHECK(r.size() == 1);
    const Detection* small = near(r, 103.5f, 63.5f);
    CHECK(small && small->from_crop);
    if (small) NEAR(small->box.width(), 16, 0.8);

    // Shapes that do not fit the input, and pictures without pixels.
    Image upright = road(120, 300);
    paint(upright, 40, 160, 10, false);
    CHECK(near(d.run(upright, {20, 130, 100, 190}), 44.5f, 164.5f) != nullptr);
    CHECK(d.run(Image{}).empty());
    Image torn = road(192, 128);
    torn.rgb.resize(10);
    CHECK(d.run(torn).empty());
    CHECK(d.run(i, {500, 500, 900, 900}).size() == 2);          // a crop outside the picture does no harm

    // Black all over is night. A clear sky above a black road is none, although this picture is dark on average.
    CHECK(d.run(i).front().dark);
    Image noon = i;
    noon.t = 100;
    for (size_t k = 0; k < 192 * 20 * 3; ++k) noon.rgb[k] = k % 3 ? 200 : 0;
    r = d.run(noon);
    CHECK(r.size() == 2 && !r[0].dark && !r[1].dark);

    // The road crop: around the horizon, and where a bend leads.
    Intrinsics cam{1280, 960, 1000, 1000, 639.5f, 479.5f};
    CameraPose pose;
    pose.pitch = 0.05f;
    const Box ahead = Detector::roadCrop(cam, pose, 0);
    NEAR((ahead.x0 + ahead.x1) / 2, 639.5, 1);
    const RoadView view{cam, pose, 0};
    NEAR((ahead.y0 + ahead.y1) / 2, view.horizon(639.5f), 2);
    CHECK(ahead.width() > 350 && ahead.width() < 640);
    const Box bend = Detector::roadCrop(cam, pose, 1.0f / 500);
    NEAR((bend.x0 + bend.x1) / 2, 639.5 + 1000 * 60 / 1000.0, 5);   // 60²/2/500 = 3.6 m to the right at 60 m
    const Box extreme = Detector::roadCrop(cam, pose, -0.5f);
    CHECK(extreme.x0 >= 0 && extreme.x1 <= 1280);
    CHECK(Detector::roadCrop(Intrinsics{}, pose, 0).width() == 0);
    testHelper();
    return REPORT();
}
