#include "check.hpp"
#include "miles/detector.hpp"
#include "miles/road.hpp"
#include <algorithm>
#include <string>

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

} // namespace

int main() {
    Detector d;
    CHECK(!d.loaded());
    CHECK(d.run(road(192, 128)).empty());                       // not loaded: no result, no crash
    CHECK(!d.load(kFolder + "missing.onnx", 2));
    CHECK(!d.load(kFolder + "test_detector.cpp", 2));           // not a model at all
    CHECK(!d.load(kFolder + "wrong.onnx", 2));                  // a model, but not this kind
    CHECK(!d.loaded());
    CHECK(d.load(kFolder + "blocks.onnx", 2));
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
    return REPORT();
}
