#ifndef MILES_TESTS_GROUND_WORLD_HPP
#define MILES_TESTS_GROUND_WORLD_HPP

/// @file ground_world.hpp
/// @brief Made-up ground with exactly known heights, seen by a camera on a car: what the network and SLAM would say about it.

#include "miles/terrain.hpp"
#include <cmath>
#include <functional>
#include <random>

namespace world {

using namespace miles;

struct Ground {
    /// Height [m], positive up, at a place of the level axes.
    std::function<double(double, double)> up = [](double, double) { return 0.0; };
    std::function<GroundKind(double, double)> kind = [](double, double) { return GroundKind::EASY; };
};

/// A pose of the lens `high` above the ground, looking along `heading` (clockwise, seen from above), nose down by `pitch`, leaning right by `roll` [rad].
inline SlamPose poseAt(const Ground& g, double x, double y, double heading, double high = 1.4, double pitch = 0, double roll = 0) {
    SlamPose p;
    p.state = SlamState::TRACKING;
    p.place = {x, y, -(g.up(x, y) + high)};
    const double h = heading / 2, n = -pitch / 2, r = roll / 2;                    // body to level: heading about down, then nose up, then lean
    const double ch = std::cos(h), sh = std::sin(h), cn = std::cos(n), sn = std::sin(n), cr = std::cos(r), sr = std::sin(r);
    p.turn = {ch * cn * cr + sh * sn * sr, ch * cn * sr - sh * sn * cr, ch * sn * cr + sh * cn * sr, sh * cn * cr - ch * sn * sr};
    return p;
}

struct Camera {
    Intrinsics cam{960, 1280, 950, 950, 479.5f, 639.5f};
    Box area{-0.5f, 400, 959.5f, 948.6f};          ///< Part that the network sees
    int columns = 196, rows = 112;
};

/// Point that a ray from the lens through (u, v) meets; `t` metres ahead of the camera, 0 = sky.
inline double ahead(const Ground& g, const SlamPose& p, const Intrinsics& cam, double u, double v) {
    const auto b = bodyAxes(p);
    const double r = (u - static_cast<double>(cam.cx)) / static_cast<double>(cam.fx), d = (v - static_cast<double>(cam.cy)) / static_cast<double>(cam.fy);
    double ray[3];
    for (size_t i = 0; i < 3; ++i) ray[i] = b[0][i] + r * b[1][i] + d * b[2][i];
    const auto above = [&](double t) { return -(p.place[2] + t * ray[2]) - g.up(p.place[0] + t * ray[0], p.place[1] + t * ray[1]); };
    double near = 0.3;
    for (double t = near; t < 120; t += std::max(0.03, 0.012 * t)) {
        const double high = above(t);
        if (high > 15) break;                      // on its way to the sky
        if (high <= 0) {
            double far = t;
            for (int i = 0; i < 25; ++i) { const double m = (near + far) / 2; (above(m) > 0 ? near : far) = m; }
            return far;
        }
        near = t;
    }
    return 0;
}

/// What the network says: 1 / distance, but with a size and a zero that it does not tell.
inline GroundLook look(const Ground& g, const SlamPose& p, const Camera& c, float size = 7, float zero = 0.4f, bool kinds = true) {
    GroundLook l;
    l.t = p.t;
    l.area = c.area;
    l.depth_columns = c.columns;
    l.depth_rows = c.rows;
    l.kind_columns = c.columns / 2;
    l.kind_rows = c.rows / 2;
    const auto b = bodyAxes(p);
    const double w = static_cast<double>(c.area.width()), h = static_cast<double>(c.area.height());
    const auto place = [&](int column, int row, int columns, int rows) {
        return std::pair<double, double>{static_cast<double>(c.area.x0) + (column + 0.5) * w / columns, static_cast<double>(c.area.y0) + (row + 0.5) * h / rows};
    };
    for (int r = 0; r < c.rows; ++r) for (int k = 0; k < c.columns; ++k) {
        const auto [u, v] = place(k, r, c.columns, c.rows);
        const double t = ahead(g, p, c.cam, u, v);
        l.depth.push_back(t > 0 ? size / static_cast<float>(t) + zero : 0);        // of the sky it says 0
    }
    if (!kinds) { l.kind_columns = l.kind_rows = 0; return l; }
    for (int r = 0; r < l.kind_rows; ++r) for (int k = 0; k < l.kind_columns; ++k) {
        const auto [u, v] = place(k, r, l.kind_columns, l.kind_rows);
        const double t = ahead(g, p, c.cam, u, v), right = (u - static_cast<double>(c.cam.cx)) / static_cast<double>(c.cam.fx), down = (v - static_cast<double>(c.cam.cy)) / static_cast<double>(c.cam.fy);
        const auto at = [&](size_t i) { return p.place[i] + t * (b[0][i] + right * b[1][i] + down * b[2][i]); };
        l.kind.push_back(static_cast<uint8_t>(t > 0 ? g.kind(at(0), at(1)) : GroundKind::SKY));
        l.sure.push_back(230);
    }
    return l;
}

/// What SLAM knows about the same picture: `count` points at random places of what the network sees, their distances wrong by `error` (relative).
inline SlamView view(const Ground& g, const SlamPose& p, const Camera& c, int count, double error, std::mt19937& rng, double farthest = 40) {
    SlamView s;
    s.pose = p;
    s.cam = c.cam;
    s.lens_height = 1.4f;
    std::uniform_real_distribution<double> across(static_cast<double>(c.area.x0) + 5, static_cast<double>(c.area.x1) - 5), down(static_cast<double>(c.area.y0) + 5, static_cast<double>(c.area.y1) - 5);
    std::normal_distribution<double> noise;
    for (int tries = 0; static_cast<int>(s.points.size()) < count && tries < 100 * count; ++tries) {
        const double u = across(rng), v = down(rng), t = ahead(g, p, c.cam, u, v);
        if (t < 1 || t > farthest) continue;
        s.points.push_back({static_cast<float>(u), static_cast<float>(v), static_cast<float>(t * (1 + error * noise(rng))), static_cast<float>(t * std::max(error, 0.01))});
    }
    return s;
}

} // namespace world

#endif
