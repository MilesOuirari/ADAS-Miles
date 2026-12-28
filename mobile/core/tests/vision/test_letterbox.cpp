#include "check.hpp"
#include "../../src/vision/letterbox.hpp"

using namespace miles;

namespace {
Image picture(int w, int h) {
    Image i;
    i.cam.width = w;
    i.cam.height = h;
    i.rgb.assign(static_cast<size_t>(w * h * 3), 0);
    return i;
}
} // namespace

int main() {
    Letterbox box;
    // A ramp from left to right with a different slope per colour, reduced by 2.5.
    Image i = picture(200, 100);
    for (int y = 0; y < 100; ++y) for (int x = 0; x < 200; ++x) {
        uint8_t* p = &i.rgb[static_cast<size_t>((y * 200 + x) * 3)];
        p[0] = static_cast<uint8_t>(x);
        p[1] = static_cast<uint8_t>(2 * y);
        p[2] = 40;
    }
    const int w = 80, h = 64;
    std::vector<float> t(static_cast<size_t>(w * h * 3) + 1, -7.0f);
    NEAR(box.fill(i, {0, 0, 200, 100}, w, h, 1, t.data()), 2.5, 1e-6);
    CHECK(t.back() == -7.0f);                                  // stays inside its memory
    auto at = [&](int colour, int x, int y) { return t[static_cast<size_t>((y * w + x) * 3 + colour)]; };
    for (int x : {1, 20, 41, 78}) for (int y : {1, 17, 38}) {
        NEAR(at(0, x, y), 40, 0.01);                           // blue comes first
        NEAR(at(1, x, y), 2 * ((y + 0.5) * 2.5 - 0.5), 0.6);
        NEAR(at(2, x, y), (x + 0.5) * 2.5 - 0.5, 0.6);         // middle of output = middle of input pixels
    }
    for (int x = 0; x < w; ++x) CHECK(at(2, x, 40) == 114 && at(0, x, h - 1) == 114);   // rest is grey

    // Reducing takes the mean: no thin line gets lost, whatever its position.
    for (int line : {50, 51, 52, 53}) {
        Image n = picture(200, 100);
        for (int y = 0; y < 100; ++y) n.rgb[static_cast<size_t>((y * 200 + line) * 3)] = 250;
        box.fill(n, {0, 0, 200, 100}, w, h, 1, t.data());
        float sum = 0;
        for (int x = 0; x < w; ++x) sum += at(2, x, 20);
        NEAR(sum, 100, 12);                                    // 250 / 2.5
    }

    // Enlarging a part interpolates and starts at the right place.
    NEAR(box.fill(i, {40, 10, 40, 32}, w, h, 1, t.data()), 0.5, 1e-6);
    NEAR(at(2, 40, 30), 40 + 40.5 * 0.5 - 0.5, 0.3);
    NEAR(at(1, 40, 30), 2 * (10 + 30.5 * 0.5 - 0.5), 0.3);
    CHECK(at(2, w - 1, h - 1) != 114);                         // same shape: no padding

    // Same shape, same size: an exact copy.
    box.fill(i, {5, 6, 80, 64}, w, h, 1, t.data());
    NEAR(at(2, 7, 9), 12, 1e-4);
    NEAR(at(1, 7, 9), 30, 1e-4);

    // Brightened for the night: black and white stay, the dark parts gain most.
    Image dark = picture(80, 64);
    for (size_t k = 0; k < dark.rgb.size(); k += 3) { dark.rgb[k] = 16; dark.rgb[k + 1] = 255; }
    box.fill(dark, {0, 0, 80, 64}, w, h, 0.5f, t.data());
    NEAR(at(2, 7, 9), 255 * std::sqrt(16 / 255.0), 0.01);
    NEAR(at(1, 7, 9), 255, 0.01);
    NEAR(at(0, 7, 9), 0, 0.01);
    box.fill(dark, {0, 0, 80, 64}, w, h, 1, t.data());         // and the next day it is off again
    NEAR(at(2, 7, 9), 16, 0.01);
    CHECK(box.fill(dark, {0, 0, 80, 64}, w, h, 0, t.data()) == 0);
    CHECK(box.fill(dark, {0, 0, 80, 64}, w, h, NAN, t.data()) == 0);

    // How dark it is: the road and the sky count, a white bonnet does not.
    Image night = picture(320, 240);
    for (size_t k = night.rgb.size() / 2; k < night.rgb.size(); ++k) night.rgb[k] = 255;
    NEAR(brightness(night, {0, 0, 320, 240}), 0, 1e-6);
    for (size_t k = 0; k < night.rgb.size() / 2; ++k) night.rgb[k] = 90;
    NEAR(brightness(night, {0, 0, 320, 240}), 90, 1e-3);
    CHECK(brightness(Image{}, {0, 0, 320, 240}) == 0);
    CHECK(nightGamma(150) == 1 && nightGamma(80) == 1);
    CHECK(nightGamma(20) > 0.5f && nightGamma(20) < 0.7f);
    CHECK(nightGamma(55) > nightGamma(50) && nightGamma(50) > nightGamma(20));

    // The headlights of an oncoming car do not make it day, a dull day does not become night, and the night ends.
    Night dusk, dull;
    CHECK(!dusk.at(1, 90) && dusk.at(2, 30));
    for (double t = 2.1; t < 27; t += 0.1) CHECK(dusk.at(t, 90));
    CHECK(!dusk.at(40, 90) && dusk.at(41, 30) && !dusk.at(3, 90));
    CHECK(dull.at(1, 60) && !dull.at(1.1, 90));

    // Parts outside the picture and missing pixels are refused.
    CHECK(box.fill(i, {150, 0, 80, 64}, w, h, 1, t.data()) == 0);
    CHECK(box.fill(i, {-1, 0, 80, 64}, w, h, 1, t.data()) == 0);
    CHECK(box.fill(i, {0, 0, 0, 0}, w, h, 1, t.data()) == 0);
    i.rgb.resize(100);
    CHECK(box.fill(i, {0, 0, 80, 64}, w, h, 1, t.data()) == 0);
    return REPORT();
}
