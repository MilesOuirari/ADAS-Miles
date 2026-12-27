#include "check.hpp"
#include "../../src/signs/sign_net.hpp"
#include "../../src/signs/view.hpp"
#include <string>

using namespace miles;

namespace {

std::string here() {
    const std::string f = __FILE__;
    return f.substr(0, f.find_last_of("/\\") + 1);
}

Image picture(int w, int h) {
    Image m;
    m.cam = {w, h, 900, 900, 0.5f * static_cast<float>(w - 1), 0.5f * static_cast<float>(h - 1)};
    m.rgb.assign(static_cast<size_t>(w * h * 3), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &m.rgb[static_cast<size_t>(3 * (y * w + x))];
            p[0] = static_cast<uint8_t>(2 * x);          // red rises to the right, green downwards
            p[1] = static_cast<uint8_t>(3 * y);
            p[2] = 77;
        }
    }
    return m;
}

void views() {
    const Image m = picture(100, 60);
    std::vector<float> v(3 * 16 * 8);
    // Twice enlarged, starting at x = 10, y = 20: pixel (i, j) looks at 10 + (i + 0.5) / 2.
    cutView(m, 10, 20, 0.5f, 16, 8, v.data());
    NEAR(v[0], 2 * 10.25, 1e-3);
    NEAR(v[5], 2 * 12.75, 1e-3);
    NEAR(v[128 + 3 * 16], 3 * 21.75, 1e-3);
    NEAR(v[256 + 50], 77, 1e-3);
    // Three times smaller: the mean of 3 x 3 pixels.
    cutView(m, 10, 3, 3.0f, 16, 8, v.data());
    NEAR(v[2], 2 * 17.5, 1e-3);
    NEAR(v[128 + 16], 3 * 7.5, 1e-3);
    // Outside the picture the border goes on.
    cutView(m, -50, -50, 1.0f, 16, 8, v.data());
    NEAR(v[0], 0, 1e-3);
    cutView(m, 500, 500, 1.0f, 16, 8, v.data());
    NEAR(v[0], 2 * 99, 1e-3);
    NEAR(v[128], 3 * 59, 1e-3);

    std::vector<float> r(3 * 20 * 10);
    copyRows(m, 5, 1, 20, 10, r.data());
    NEAR(r[3], 6, 1e-3);
    NEAR(r[200 + 2 * 20], 21, 1e-3);
    copyRows(m, 5, 4, 20, 10, r.data());
    NEAR(r[3], 2 * 13.5, 1e-3);
    NEAR(r[200 + 2 * 20], 3 * 14.5, 1e-3);
}

void wrongModels() {
    SignNet net;
    CHECK(!net.loaded());
    CHECK(!net.load(here() + "no_such_file.onnx", 1));
    CHECK(!net.load(here() + "../vision/blocks.onnx", 1));       // other networks
    CHECK(!net.load(here() + "../vision/wrong.onnx", 1));
    CHECK(!net.load(here() + "test_sign_net.cpp", 1));
    CHECK(!net.loaded());
    std::vector<Disc> found{{1, 2, 3, 4}};
    std::vector<Reading> readings(2);
    net.find(picture(640, 480), 0, 400, found);
    std::vector<Disc> one{{100, 100, 20, 1}};
    net.read(picture(640, 480), one, readings);
    CHECK(found.empty() && readings.empty());
}

void anyPicture() {
    SignNet net;
    CHECK(net.load(here() + "../../../models/bundled/signs.onnx", 1));
    CHECK(net.loaded());
    std::vector<Disc> found;
    std::vector<Reading> readings;
    const int sizes[][2] = {{64, 64}, {200, 700}, {1280, 720}, {1279, 719}, {1920, 1080}, {3000, 500}};
    for (const auto& s : sizes) {
        const Image m = picture(s[0], s[1]);
        net.find(m, -20, 5000, found);
        CHECK(found.size() <= 12);
        for (const Disc& d : found) CHECK(d.x > -20 && d.x < static_cast<float>(s[0] + 20) && d.d > 0 && d.score >= 0.4f);
        net.find(m, s[1] - 10, 200, found);              // nothing left to search
        CHECK(found.empty());
    }
    const Image m = picture(640, 480);
    std::vector<Disc> discs;
    net.read(m, discs, readings);
    CHECK(readings.empty());
    discs = {{-500, -500, 1, 1}, {320, 240, 4000, 1}, {639, 479, 30, 1}};
    net.read(m, discs, readings);
    CHECK(readings.size() == 3 && discs.size() == 3);
    for (const Disc& d : discs) CHECK(std::isfinite(d.x + d.y) && d.d > 0);
    for (const Reading& r : readings) {
        float a = 0, b = 0;
        for (float p : r.sign) a += p;
        for (float p : r.plate) b += p;
        NEAR(a, 1, 1e-3);
        NEAR(b, 1, 1e-3);
    }
    CHECK(!net.load(here() + "no_such_file.onnx", 1));           // the old one must not go on
    CHECK(!net.loaded());
}

} // namespace

int main() {
    views();
    wrongModels();
    anyPicture();
    return REPORT();
}
