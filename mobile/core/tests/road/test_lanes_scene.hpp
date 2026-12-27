#ifndef MILES_TESTS_LANES_SCENE_HPP
#define MILES_TESTS_LANES_SCENE_HPP

/// Draws the road as a camera sees it, for the tests of LaneFinder and
/// Calibrator: asphalt with grain that stays in its place, painted lines,
/// bends, obstacles. Uses RoadView only, not the code under test.

#include "miles/road.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <vector>

namespace scene {

constexpr double kDegree = 3.14159265358979323846 / 180;

struct Stripe {
    double side = 0;                    ///< Right of the middle of the own lane [m]
    double width = 0.15;                ///< [m]
    double dash = 0, period = 0;        ///< Painted and total length [m]; 0 = solid
};

struct Road {
    double curvature = 0;               ///< Positive = right bend [1/m]
    std::vector<Stripe> stripes;
    double asphalt = 90, paint = 200, sky = 210;   ///< Gray levels
    double grain = 10;                  ///< Of the asphalt [gray levels]
    double noise = 2;                   ///< Of the camera
    /// Changes the gray level of a point of the road: s along, n across the road [m].
    std::function<double(double s, double n, double gray)> extra;
};

/// Lane of the given width, solid on the right, dashed on the left.
inline Road lane(double width = 3.6, double curvature = 0) {
    Road r;
    r.curvature = curvature;
    r.stripes = {{-width / 2, 0.15, 4, 12}, {width / 2, 0.15, 0, 0}};
    return r;
}

class Car {
public:
    miles::Intrinsics cam{640, 480, 500, 500, 319.5f, 239.5f};
    miles::CameraPose pose;             ///< Truth
    float  bump = 0;                    ///< Momentary nose-down angle that no sensor reports [rad]
    double t = 100, speed = 25, turn = 0;   ///< [s], [m/s], [rad/s]
    double x = 0, y = 0, heading = 0;   ///< In the world; the road starts at 0, 0 along x

    Car() { pose.height = 1.3f; pose.pitch = 0.05f; }

    void follow(const Road& r) { turn = speed * r.curvature; }

    void move(double dt) {
        const double middle = heading + 0.5 * turn * dt;
        x += speed * dt * std::cos(middle);
        y += speed * dt * std::sin(middle);
        heading += turn * dt;
        t += dt;
    }

    miles::EgoMotion ego() const {
        miles::EgoMotion e;
        e.t = t;
        e.speed = static_cast<float>(speed);
        e.speed_sigma = 0.2f;
        e.yaw_rate = static_cast<float>(turn);
        return e;
    }

    miles::Image look(const Road& r) {
        miles::Image out;
        out.t = t;
        out.cam = cam;
        const size_t size = static_cast<size_t>(cam.width) * static_cast<size_t>(cam.height);
        out.gray.resize(size);
        prepare();
        const double c = std::cos(heading), s = std::sin(heading);
        std::minstd_rand noise(++picture_);
        for (size_t i = 0; i < size; ++i) {
            const Point& p = map_[i];
            double g = r.sky;
            if (p.x > 0) g = ground(r, x + c * p.x - s * p.y, y + s * p.x + c * p.y, p);
            g += r.noise * (static_cast<double>(noise()) / 1073741824.0 - 1);      // -1..1
            out.gray[i] = static_cast<uint8_t>(std::clamp(g, 0.0, 255.0));
        }
        return out;
    }

    /// Repeatable, 0..1.
    static double random(int a, int b) {
        uint32_t h = static_cast<uint32_t>(a) * 0x9E3779B1u ^ static_cast<uint32_t>(b) * 0x85EBCA77u;
        h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
        return static_cast<double>(h) / 4294967296.0;
    }

private:
    struct Point { float x = 0, y = 0, wide = 0, deep = 0; };   ///< On the road, and size of a pixel there [m]

    void prepare() {
        const float key[6] = {pose.pitch + bump, pose.yaw, pose.roll, pose.height, static_cast<float>(cam.width), cam.fx};
        if (std::equal(key, key + 6, key_)) return;
        std::copy(key, key + 6, key_);
        miles::RoadView view{cam, pose, bump};
        map_.assign(static_cast<size_t>(cam.width) * static_cast<size_t>(cam.height), Point());
        for (int v = 0; v < cam.height; ++v) for (int u = 0; u < cam.width; ++u) {
            Point& p = map_[static_cast<size_t>(v) * static_cast<size_t>(cam.width) + static_cast<size_t>(u)];
            if (!view.toRoad(static_cast<float>(u), static_cast<float>(v), p.x, p.y) || p.x > 400) { p.x = 0; continue; }
            p.wide = p.x / cam.fx;
            p.deep = p.x * p.x / (pose.height * cam.fy);
        }
    }

    double ground(const Road& r, double wx, double wy, const Point& p) const {
        double along = wx, across = wy;
        if (r.curvature != 0) {
            const double radius = 1 / r.curvature;
            along = radius * std::atan2(wx * (r.curvature > 0 ? 1 : -1), (radius - wy) * (r.curvature > 0 ? 1 : -1));
            across = radius - std::copysign(std::hypot(wx, wy - radius), radius);
        }
        double g = r.asphalt;
        if (p.x < 25) g += r.grain * (smooth(wx / 0.12, wy / 0.12) + smooth(wx / 0.4 + 99, wy / 0.4) - 1);
        for (const Stripe& s : r.stripes) {
            double cover = (s.width / 2 + p.wide / 2 - std::fabs(across - s.side)) / p.wide;
            if (cover <= 0) continue;
            cover = std::min(cover, s.width / p.wide);
            if (s.period > 0) {
                double part = std::fmod(along, s.period);
                if (part < 0) part += s.period;
                const double inside = std::min(part, s.dash - part);       // m to the nearer end
                cover = std::min(1.0, cover) * std::clamp(0.5 + inside / p.deep, 0.0, 1.0);
            }
            g += (r.paint - g) * std::min(1.0, cover);
        }
        return r.extra ? r.extra(along, across, g) : g;
    }

    /// Smooth random field, 0..1.
    static double smooth(double a, double b) {
        const double fa = std::floor(a), fb = std::floor(b);
        const int    ia = static_cast<int>(fa), ib = static_cast<int>(fb);
        const double pa = a - fa, pb = b - fb;
        return (random(ia, ib) * (1 - pa) + random(ia + 1, ib) * pa) * (1 - pb) +
               (random(ia, ib + 1) * (1 - pa) + random(ia + 1, ib + 1) * pa) * pb;
    }

    std::vector<Point> map_;
    float key_[6] = {};
    unsigned picture_ = 0;
};

} // namespace scene

#endif
