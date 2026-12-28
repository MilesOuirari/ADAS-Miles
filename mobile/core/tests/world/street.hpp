#ifndef MILES_TESTS_WORLD_STREET_HPP
#define MILES_TESTS_WORLD_STREET_HPP

/// Made-up streets with exactly known places, seen as label fields from a driving car.
#include "miles/road.hpp"
#include "miles/surroundings.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <vector>

namespace street {

using namespace miles;

/// Upright rectangle on the ground from (u0, v0) to (u1, v1).
struct Wall { double u0, v0, u1, v1; float bottom, top; Surface kind; };
struct Light { double u, v; float bottom; LightColour colour; int8_t arrow = 0; };

struct Street {
    std::function<Surface(double u, double v)> ground;
    std::vector<Wall>  walls;
    std::vector<Light> lights;

    /// A mast: as wide as `width`, always facing the viewer.
    struct Mast { double u, v; float bottom, top, width; Surface kind; };
    std::vector<Mast> masts;
};

struct Car { double u = 0, v = 0, h = 0; };

struct Eye {
    Intrinsics cam{960, 540, 780, 780, 479.5f, 269.5f};
    CameraPose pose;
    int columns = 160, rows = 96;
    bool tells_range = false;              ///< The network says how far away things are
    Eye() { pose.height = 1.3f; pose.valid = true; pose.progress = 1; }
};

/// Label field of the street from the lens at `car`. `extra`: error of the pitch in this picture.
inline SceneLook see(const Street& s, const Eye& eye, const Car& car, float extra = 0) {
    SceneLook out;
    out.columns = eye.columns;
    out.rows = eye.rows;
    out.area = {0, 0, static_cast<float>(eye.cam.width), static_cast<float>(eye.cam.height)};
    out.surface.assign(static_cast<size_t>(out.columns * out.rows), static_cast<uint8_t>(Surface::SKY));
    out.score.assign(out.surface.size(), 240);
    if (eye.tells_range) out.range.assign(out.surface.size(), 0.0f);
    RoadView view{eye.cam, eye.pose, extra};
    const double ch = std::cos(car.h), sh = std::sin(car.h);
    const float h = eye.pose.height, wide = out.area.width() / static_cast<float>(out.columns), tall = out.area.height() / static_cast<float>(out.rows);
    for (int r = 0; r < out.rows; ++r) for (int c = 0; c < out.columns; ++c) {
        const float u = (static_cast<float>(c) + 0.5f) * wide, v = (static_cast<float>(r) + 0.5f) * tall;
        // Direction of sight from two rows: the ground below or, above the horizon, its mirror image.
        float x = 0, y = 0, down;
        const float horizon = view.horizon(u);
        double range = 1e9;
        Surface what = Surface::SKY;
        double right;
        if (view.toRoad(u, std::max(v, horizon + 2), x, y)) right = y / x; else continue;
        if (v > horizon + 0.3f && view.toRoad(u, v, x, y)) {
            down = h / x;
            right = y / x;
            if (x < 300) {
                range = x;
                what = s.ground(car.u + x * ch - y * sh, car.v + x * sh + y * ch);
            }
        } else down = -(horizon - v) / eye.cam.fy;
        // Walls: where the vertical plane of the ray meets them.
        const double du = ch - right * sh, dv = sh + right * ch;                  // per metre ahead
        const auto hit = [&](double a, float bottom, float top, Surface kind) {
            if (a < 0.8 || a >= range) return;
            const double z = h - down * a;
            if (z < bottom || z > top) return;
            range = a;
            what = kind;
        };
        for (const Wall& w : s.walls) {
            const double eu = w.u1 - w.u0, ev = w.v1 - w.v0, det = du * ev - dv * eu;
            if (std::fabs(det) < 1e-9) continue;
            const double pu = w.u0 - car.u, pv = w.v0 - car.v, a = (pu * ev - pv * eu) / det, k = (pu * dv - pv * du) / det;
            if (k >= 0 && k <= 1) hit(a, w.bottom, w.top, w.kind);
        }
        for (const Street::Mast& m : s.masts) {
            const double pu = m.u - car.u, pv = m.v - car.v, a = pu * ch + pv * sh, side = pv * ch - pu * sh;
            // Thin things fill a cell from a quarter of its width on.
            const double half = std::max(0.5 * m.width, 0.5 * a * wide / eye.cam.fx);
            if (a > 0 && m.width > 0.25 * a * wide / eye.cam.fx && std::fabs(side - right * a) <= half) hit(a, m.bottom, m.top, m.kind);
        }
        const size_t i = static_cast<size_t>(r * out.columns + c);
        out.surface[i] = static_cast<uint8_t>(what);
        if (eye.tells_range && range < 200) out.range[i] = static_cast<float>(range) / eye.cam.fx;
    }
    for (const Light& l : s.lights) {
        const double pu = l.u - car.u, pv = l.v - car.v, x = pu * ch + pv * sh, y = pv * ch - pu * sh;
        float u0, v0, u1, v1;
        if (x < 3 || x > 90) continue;
        if (!view.toPixel(static_cast<float>(x), static_cast<float>(y) - 0.16f, l.bottom + 0.9f, u0, v0)) continue;
        if (!view.toPixel(static_cast<float>(x), static_cast<float>(y) + 0.16f, l.bottom, u1, v1)) continue;
        if (u0 < 0 || v0 < 0 || u1 >= static_cast<float>(eye.cam.width) || v1 >= static_cast<float>(eye.cam.height)) continue;
        out.lights.push_back({{u0, v0, u1, v1}, 0.9f, l.colour, 0.9f, l.arrow});
    }
    return out;
}

/// Drives through a street and feeds the map.
class Drive {
public:
    explicit Drive(const Street& s, Eye eye = {}) : street_(s), eye_(eye) {}
    Car car;
    double t = 10;
    float speed = 10, yaw_rate = 0;
    float pitch_noise = 0;                 ///< One standard deviation, different in every look [rad]
    float label_noise = 0;                 ///< Share of cells with a wrong label
    double interval = 0.1;                 ///< Between two looks [s]
    std::vector<Track> tracks;
    SurroundingsMap map;

    EgoMotion ego() const {
        EgoMotion e;
        e.t = t;
        e.speed = speed;
        e.speed_sigma = 0.1f;
        e.yaw_rate = yaw_rate;
        return e;
    }
    void look() { feed(see(street_, eye_, car, pitch_noise > 0 ? pitch_noise * normal_(random_) : 0)); }
    void feed(SceneLook l) {
        for (uint8_t& s : l.surface) if (label_noise > 0 && uniform_(random_) < label_noise) s = static_cast<uint8_t>(random_() % 8);
        map.update(t, eye_.cam, eye_.pose, ego(), {}, tracks, l);
    }
    void step() {
        const double way = speed * interval, turn = yaw_rate * interval;
        car.u += way * std::cos(car.h + turn / 2);
        car.v += way * std::sin(car.h + turn / 2);
        car.h += turn;
        t += interval;
    }
    void go(double seconds) { for (double end = t + seconds; t < end - 1e-6;) { step(); look(); } }
    /// Place of a map point seen from the car.
    void seen(double u, double v, double& x, double& y) const {
        const double du = u - car.u, dv = v - car.v;
        x = du * std::cos(car.h) + dv * std::sin(car.h);
        y = dv * std::cos(car.h) - du * std::sin(car.h);
    }
    const Eye& eye() const { return eye_; }

private:
    const Street& street_;
    Eye eye_;
    std::mt19937 random_{7};
    std::normal_distribution<float> normal_;
    std::uniform_real_distribution<float> uniform_;
};

} // namespace street

#endif
