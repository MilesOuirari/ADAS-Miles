#include "check.hpp"
#include "miles/terrain.hpp"
#include <algorithm>
#include <cmath>
#include <string>

using namespace miles;

// The small networks come from tools/offroad/make_ground_models.py: red = near and hard, green = slow, blue = sky, black = easy.

namespace {

const std::string kFolder = std::string(__FILE__).substr(0, std::string(__FILE__).find_last_of("/\\") + 1);
constexpr int kEasy = static_cast<int>(GroundKind::EASY), kSlow = static_cast<int>(GroundKind::SLOW), kHard = static_cast<int>(GroundKind::HARD),
              kSky = static_cast<int>(GroundKind::SKY);

Image picture(int w, int h) {
    Image i;
    i.t = 12.5;
    i.cam = {w, h, 0.8f * static_cast<float>(w), 0.8f * static_cast<float>(w), static_cast<float>(w) / 2 - 0.5f, static_cast<float>(h) / 2 - 0.5f};
    i.rgb.assign(static_cast<size_t>(w * h * 3), 0);
    return i;
}

void paint(Image& i, int x0, int y0, int x1, int y1, int plane, uint8_t value = 255) {
    for (int v = y0; v < y1; ++v) for (int u = x0; u < x1; ++u) i.rgb[static_cast<size_t>((v * i.width() + u) * 3 + plane)] = value;
}

/// What the look says about a place of the picture.
size_t cell(const Box& area, int columns, int rows, float u, float v) {
    const int c = static_cast<int>((u - area.x0) / area.width() * static_cast<float>(columns)), r = static_cast<int>((v - area.y0) / area.height() * static_cast<float>(rows));
    return static_cast<size_t>(std::clamp(r, 0, rows - 1) * columns + std::clamp(c, 0, columns - 1));
}

void testArea() {
    GroundReader r;
    CHECK(r.area({480, 640, 500, 500, 239.5f, 319.5f}, 320).width() == 0);         // nothing is known before load()
    CHECK(r.load(kFolder + "ground.tflite", 1));
    // Upright phone: full width, 3:2, its middle a fifth of its height below the horizon.
    const Box a = r.area({480, 640, 500, 500, 239.5f, 319.5f}, 300);
    NEAR(a.x0, -0.5, 1e-3); NEAR(a.x1, 479.5, 1e-3);
    NEAR(a.height(), 320, 1e-3);
    NEAR((a.y0 + a.y1) / 2, 300 + 0.2 * 320, 1e-3);
    // Camera far down or up: moved into the picture, never cut.
    const Box low = r.area({480, 640, 500, 500, 239.5f, 319.5f}, 900), high = r.area({480, 640, 500, 500, 239.5f, 319.5f}, -400);
    NEAR(low.y1, 639.5, 1e-3); NEAR(low.height(), 320, 1e-3);
    NEAR(high.y0, -0.5, 1e-3); NEAR(high.height(), 320, 1e-3);
    CHECK(std::isfinite(r.area({480, 640, 500, 500, 239.5f, 319.5f}, NAN).y0));
    // A phone that lies on its side sees a wide, low picture: full height, the middle part.
    const Box wide = r.area({1000, 400, 800, 800, 499.5f, 199.5f}, 200);
    NEAR(wide.y0, -0.5, 1e-3); NEAR(wide.y1, 399.5, 1e-3);
    NEAR(wide.width(), 600, 1e-3); NEAR((wide.x0 + wide.x1) / 2, 499.5, 1e-3);
}

void testRun() {
    GroundReader r;
    GroundLook look;
    Image i = picture(480, 640);
    CHECK(!r.loaded() && !r.run(i, {0, 0, 400, 300}, look));
    CHECK(r.load(kFolder + "ground.tflite", 1) && r.loaded());
    const Box area = r.area(i.cam, 300);
    paint(i, 0, 200, 480, 264, 2);                 // a strip of sky
    paint(i, 320, 400, 400, 480, 0);               // something hard
    paint(i, 0, 400, 160, 480, 1);                 // grass
    paint(i, 0, 284, 480, 364, 0, 51);             // dark red: a little nearer
    const bool read = r.run(i, area, look);
    CHECK(read);
    if (!read) return;
    CHECK(look.t == 12.5 && look.area.y0 == area.y0);
    CHECK(look.depth_columns == 48 && look.depth_rows == 32 && look.depth.size() == 48 * 32);
    CHECK(look.kind_columns == 12 && look.kind_rows == 8 && look.kind.size() == 96 && look.sure.size() == 96);
    if (check::failed) return;
    const auto depth = [&](float u, float v) { return static_cast<double>(look.depth[cell(look.area, 48, 32, u, v)]); };
    const auto kind = [&](float u, float v) { return static_cast<int>(look.kind[cell(look.area, 12, 8, u, v)]); };
    // The colours have to arrive in the right order, between 0 and 1.
    NEAR(depth(360, 440), 2.5, 0.05);
    NEAR(depth(100, 440), 0.5, 0.05);
    NEAR(depth(240, 320), 0.9, 0.05);
    CHECK(kind(360, 440) == kHard && kind(60, 440) == kSlow && kind(240, 440) == kEasy && kind(240, 215) == kSky);
    CHECK(look.sure[cell(look.area, 12, 8, 360, 440)] > 240);
    CHECK(r.milliseconds() > 0);
    // A picture of half the size and one of three times the size say the same.
    for (const double size : {0.5, 3.0}) {
        const int w = static_cast<int>(480 * size), h = static_cast<int>(640 * size);
        Image other = picture(w, h);
        for (int v = 0; v < h; ++v) for (int u = 0; u < w; ++u) for (int c = 0; c < 3; ++c)
            other.rgb[static_cast<size_t>((v * w + u) * 3 + c)] = i.rgb[static_cast<size_t>((static_cast<int>(v / size) * 480 + static_cast<int>(u / size)) * 3 + c)];
        GroundLook second;
        CHECK(r.run(other, r.area(other.cam, static_cast<float>(300.5 * size - 0.5)), second));
        double worst = 0;
        for (size_t k = 0; k < look.depth.size(); ++k) worst = std::max(worst, std::fabs(static_cast<double>(look.depth[k] - second.depth[k])));
        std::printf("picture %4.1f times as large: depth differs by at most %.3f\n", size, worst);
        CHECK(worst < 0.25);                       // at the painted edges, 2.5 = brightest red
    }
    // Damaged calls are refused and leave an empty look.
    CHECK(!r.run(i, {}, look) && look.depth.empty());
    CHECK(!r.run(i, {0, 0, NAN, 300}, look));
    CHECK(!r.run(i, {3000, 0, 3400, 300}, look));
    Image broken = i;
    broken.rgb.resize(1000);
    CHECK(!r.run(broken, area, look));
}

void testFiles() {
    GroundReader r;
    GroundLook look;
    Image i = picture(480, 640);
    paint(i, 0, 300, 480, 640, 0);
    CHECK(r.load(kFolder + "depth_only.tflite", 1) && r.run(i, r.area(i.cam, 300), look));
    CHECK(look.depth.size() == 48 * 32 && look.kind.empty() && look.kind_columns == 0);
    CHECK(r.load(kFolder + "kinds_only.tflite", 1) && r.run(i, r.area(i.cam, 300), look));
    CHECK(look.depth.empty() && look.depth_columns == 0 && look.kind.size() == 96);
    CHECK(!r.load(kFolder + "wrong_kinds.tflite", 1) && !r.loaded() && !r.run(i, {0, 0, 400, 300}, look));
    CHECK(!r.load(kFolder + "wrong_names.tflite", 1));
    CHECK(!r.load(kFolder + "nothing.tflite", 1) && r.milliseconds() == 0);
    CHECK(r.load(kFolder + "ground.tflite", 2) && r.run(i, r.area(i.cam, 300), look));       // a good file afterwards
}

} // namespace

int main() {
    testArea();
    testRun();
    testFiles();
    return REPORT();
}
