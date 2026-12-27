#ifndef MILES_TEST_SIGHT_CHANGES_HPP
#define MILES_TEST_SIGHT_CHANGES_HPP

/// Bad weather, bad light and mishaps, applied to gray pictures.

#include "miles/types.hpp"
#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

namespace change {

using miles::Image;

inline uint8_t level(double v) { return static_cast<uint8_t>(std::clamp(v + 0.5, 0.0, 255.0)); }

template <class F> void eachPixel(Image& im, F f) {
    for (int y = 0; y < im.height(); ++y)
        for (int x = 0; x < im.width(); ++x) {
            uint8_t& p = im.gray[static_cast<size_t>(y) * static_cast<size_t>(im.width()) + static_cast<size_t>(x)];
            p = level(f(x, y, double(p)));
        }
}

/// Fog after Koschmieder. The depth follows from the row on the road; what
/// stands above the horizon is taken to be 120 m away. `visibility` in metres
/// is where 5 % of the contrast is left, `light` the brightness of the fog.
inline void fog(Image& im, double visibility, double light, double horizon = 0.5) {
    for (int y = 0; y < im.height(); ++y) {
        const double below = y - horizon * im.height();
        const double depth = below > 1 ? std::min(120.0, 1.3 * im.cam.fy / below) : 120;
        const double left = std::exp(-3 * depth / visibility);
        for (int x = 0; x < im.width(); ++x) {
            uint8_t& p = im.gray[static_cast<size_t>(y) * static_cast<size_t>(im.width()) + static_cast<size_t>(x)];
            p = level(p * left + light * (1 - left));
        }
    }
}

/// A low sun: a white disc and light scattered by lens and windscreen, which
/// the camera answers with a shorter exposure.
inline void sun(Image& im, double at_x, double at_y, double strength) {
    const double size = im.width();
    eachPixel(im, [&](int x, int y, double p) {
        const double d = std::hypot(x - at_x * im.width(), y - at_y * im.height()) / size;
        const double veil = strength * (900 * std::exp(-d * d / 0.004) + 260 * std::exp(-d / 0.18) + 40);
        return p / (1 + 0.6 * strength) + veil;
    });
}

inline void blur(Image& im, double sigma) {
    const int w = im.width(), h = im.height(), r = static_cast<int>(std::ceil(2.5 * sigma));
    std::vector<double> k, line;
    double sum = 0;
    for (int i = -r; i <= r; ++i) { k.push_back(std::exp(-0.5 * i * i / (sigma * sigma))); sum += k.back(); }
    for (double& v : k) v /= sum;
    const auto pass = [&](int count, auto at) {
        line.resize(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) {
            double v = 0;
            for (int j = -r; j <= r; ++j) v += k[static_cast<size_t>(j + r)] * at(std::clamp(i + j, 0, count - 1));
            line[static_cast<size_t>(i)] = v;
        }
        for (int i = 0; i < count; ++i) at(i) = level(line[static_cast<size_t>(i)]);
    };
    uint8_t* p = im.gray.data();
    for (int y = 0; y < h; ++y) pass(w, [&](int x) -> uint8_t& { return p[y * w + x]; });
    for (int x = 0; x < w; ++x) pass(h, [&](int y) -> uint8_t& { return p[y * w + x]; });
}

/// A finger or a sticker close to the lens: even and with a very soft rim.
inline void cover(Image& im, double at_x, double at_y, double radius, double brightness) {
    eachPixel(im, [&](int x, int y, double p) {
        const double d = std::hypot(x - at_x * im.width(), y - at_y * im.height()) / im.width();
        const double share = std::clamp((radius - d) / 0.08 + 0.5, 0.0, 1.0);
        return p * (1 - share) + brightness * share;
    });
}

inline void darken(Image& im, double factor) {
    eachPixel(im, [&](int, int, double p) { return p * factor; });
}

inline void noise(Image& im, double sigma, unsigned seed) {
    std::mt19937 dice(seed);
    std::normal_distribution<double> grain(0, sigma);
    eachPixel(im, [&](int, int, double p) { return p + grain(dice); });
}

/// Turns the camera a little: the picture moves by whole pixels.
inline void move(Image& im, int dx, int dy) {
    const std::vector<uint8_t> was = im.gray;
    const int w = im.width(), h = im.height();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            im.gray[static_cast<size_t>(y * w + x)] = was[static_cast<size_t>(std::clamp(y - dy, 0, h - 1) * w + std::clamp(x - dx, 0, w - 1))];
}

} // namespace change

#endif
