#ifndef MILES_TEST_SIGHT_SCENE_HPP
#define MILES_TEST_SIGHT_SCENE_HPP

/// Draws a simple road for SightCheck: lanes, verge, trees, cars, sky or night.

#include "miles/types.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace scene {

struct Road {
    int    width = 640, height = 360;
    double focal = 500;
    double pitch = 0;                         ///< Camera looking down [rad]
    double exposure = 1;
    bool   night = false, street_lights = false, tunnel = false, empty = false;   ///< empty: no cars, hardly any trees
    double way = 0;                           ///< Driven so far [m]
};

/// The same pseudo-random number 0..1 for the same place.
inline double grain(int64_t a, int64_t b) {
    uint64_t h = static_cast<uint64_t>(a) * 0x9E3779B97F4A7C15ull ^ (static_cast<uint64_t>(b) + 0x632BE59BD9B4E019ull) * 0xD6E8FEB86659FD93ull;
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ull;
    h ^= h >> 32;
    return static_cast<double>(h & 0xFFFF) / 65535.0;
}

inline int64_t cell(double v) { return static_cast<int64_t>(std::floor(v)); }

inline double onRoad(const Road& r, double x, double y) {
    const double along = x + r.way;
    if (std::fabs(y) > 7) return 55 + 60 * grain(cell(along * 2), cell(y * 2));
    const bool mark = std::fabs(std::fabs(y) - 1.8) < 0.08 && std::fmod(along, 12) < 6;
    return mark || std::fabs(std::fabs(y) - 6) < 0.1 ? 210 : 95 + 6 * grain(cell(along * 4), cell(y * 4));
}

inline double aboveRoad(const Road& r, double side, double up) {
    if (r.tunnel) {
        const bool lamp = up > 0.10 && up < 0.14 && std::fmod(std::fabs(side) * 60 + r.way / 4, 4) < 1;
        return lamp ? 250 : 45 + 25 * grain(cell(side * 25 + r.way / 5), cell(up * 25));
    }
    const double sky = r.night ? 6 : 195 - 60 * up;
    if (up > 0.17) return sky;                // Higher than every tree
    const double angle = side * 40 + (side > 0 ? 1 : -1) * r.way / 15;
    const double tree = (r.empty ? 0.015 : 0.05 + 0.12 * grain(cell(angle / 2), 1)) * std::min(1.0, 0.4 + 2 * std::fabs(side));
    if (up < tree) return 35 + 60 * grain(cell(angle * 4), cell(up * 160));
    return sky;
}

inline void draw(const Road& r, double t, miles::Image& im) {
    const float cx = 0.5f * static_cast<float>(r.width - 1), cy = 0.5f * static_cast<float>(r.height - 1);
    im.t = t;
    im.cam = {r.width, r.height, static_cast<float>(r.focal), static_cast<float>(r.focal), cx, cy};
    im.gray.resize(static_cast<size_t>(r.width) * static_cast<size_t>(r.height));
    uint8_t* p = im.gray.data();
    for (int v = 0; v < r.height; ++v) {
        const double down = std::tan(std::atan((v - cy) / r.focal) + r.pitch);
        const bool   road = down > 0.004;
        const double x = road ? 1.3 / down : 0, lit = road ? std::exp(-x / 25) : 0.12;     // By the own headlights
        const bool   cars = !r.empty && 1.3 - down * 25 < 1.5 && down < 1.3 / 25;
        for (int u = 0; u < r.width; ++u) {
            const double side = (u - cx) / r.focal;
            double b = road ? onRoad(r, x, x * side) : aboveRoad(r, side, -down), reach = lit;
            // Two cars: 25 m ahead and 40 m ahead on the left.
            if (cars)
                for (const auto& [far, y] : {std::pair{25.0, 0.0}, std::pair{40.0, -3.5}}) {
                    const double left = side * far - y, high = 1.3 - down * far;
                    if (std::fabs(left) < 0.9 && high > 0 && high < 1.5) {
                        const bool lamp = std::fabs(left) > 0.65 && high > 0.7 && high < 0.95;
                        b = lamp ? 235 : high > 0.95 ? 30 : high < 0.3 ? 15 : 120;
                        reach = lamp ? 1 : std::exp(-far / 25);
                    }
                }
            if (r.night) {
                b = b * reach + 5;
                if (r.street_lights) {
                    b += 0.35 * (road ? 90 : 25);
                    for (int i = 0; i < 6 && !road; ++i) {
                        const double far = 20 + 30 * i - std::fmod(r.way, 30);
                        if (far > 5 && std::hypot(std::fabs(side) - 8 / far, -down - 6 / far) < 0.4 / far + 0.004) b = 255;
                    }
                }
            }
            *p++ = static_cast<uint8_t>(std::clamp(b * r.exposure + 0.5, 0.0, 255.0));
        }
    }
}

} // namespace scene

#endif
