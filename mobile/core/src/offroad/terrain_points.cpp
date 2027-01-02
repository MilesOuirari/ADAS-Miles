/// @file terrain_points.cpp  Without the network: coarse heights from the points of SLAM alone, up to about 8 m.
#include "terrain_grid.hpp"
#include <algorithm>

namespace miles::offroad {
namespace {

constexpr float kSurePoint = 0.10f;                ///< Largest relative error of the distance of a point
constexpr double kNear = 1, kFar = 9;              ///< Points that count, ahead on the ground plan [m]
constexpr double kAside = 4;                       ///< [m]
constexpr size_t kLeast = 8;
constexpr double kReach = 1.0;                     ///< A cell needs a point as near as this [m]
constexpr double kBell = 0.6;                      ///< How far a point pulls the plane [m]

struct Spot { double ahead, aside, up; };

/// up = a + b * ahead + c * aside through most of the spots. Little slope sideways is assumed if the points do not tell.
bool plane(const std::vector<Spot>& spots, std::array<double, 3>& out) {
    std::vector<double> trust(spots.size(), 1.0);
    for (int round = 0; round < 10; ++round) {
        double m[3][4] = {{1e-9, 0, 0, 0}, {0, 0.05, 0, 0}, {0, 0, 0.2, 0}};
        for (size_t i = 0; i < spots.size(); ++i) {
            const double row[4] = {1, spots[i].ahead, spots[i].aside, spots[i].up};
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) m[r][c] += trust[i] * row[r] * row[c];
        }
        for (int k = 0; k < 3; ++k) {              // positive definite: no exchange of rows is needed
            if (!(m[k][k] > 1e-12)) return false;
            for (int r = 0; r < 3; ++r) if (r != k) {
                const double f = m[r][k] / m[k][k];
                for (int c = k; c < 4; ++c) m[r][c] -= f * m[k][c];
            }
        }
        for (size_t k = 0; k < 3; ++k) out[k] = m[k][3] / m[k][k];
        for (size_t i = 0; i < spots.size(); ++i) {
            const double e = (spots[i].up - out[0] - out[1] * spots[i].ahead - out[2] * spots[i].aside) / 0.1;
            trust[i] = 1 / (1 + e * e);
        }
    }
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

} // namespace

const std::vector<Vote>& Votes::read(const SlamView& view, int x0, int y0) {
    const Eye eye(view);
    lens_ = eye.lens;
    begin(x0, y0);
    const double flat = std::hypot(eye.ahead.x, eye.ahead.y);
    if (flat < 0.2 || !(view.cam.fx > 0 && view.cam.fy > 0)) return votes_;         // looks straight down or up
    const double ex = eye.ahead.x / flat, ey = eye.ahead.y / flat;
    std::vector<Spot> spots;
    for (const SlamPoint& p : view.points) {
        if (!(p.depth > 0 && p.sigma < kSurePoint * p.depth)) continue;
        const double z = static_cast<double>(p.depth);
        const V3 d = (eye.ahead + eye.right * (static_cast<double>(p.u - view.cam.cx) / static_cast<double>(view.cam.fx)) +
                      eye.down * (static_cast<double>(p.v - view.cam.cy) / static_cast<double>(view.cam.fy))) * z;
        const Spot s{d.x * ex + d.y * ey, d.y * ex - d.x * ey, -(eye.lens.z + d.z)};
        if (s.ahead > kNear && s.ahead < kFar && std::fabs(s.aside) < kAside) spots.push_back(s);
    }
    std::array<double, 3> ground{};
    if (spots.size() < kLeast || !plane(spots, ground)) return votes_;
    for (Spot& s : spots) s.up = std::clamp(s.up - ground[0] - ground[1] * s.ahead - ground[2] * s.aside, -0.5, 0.5);
    const double step = static_cast<double>(kCell) * 0.9;
    for (double a = kNear; a < kFar; a += step) for (double b = -kAside; b < kAside; b += step) {
        double weight = 0.5, sum = 0, nearest = 1e9;
        for (const Spot& s : spots) {
            const double d2 = (s.ahead - a) * (s.ahead - a) + (s.aside - b) * (s.aside - b), w = std::exp(-d2 / (2 * kBell * kBell));
            nearest = std::min(nearest, d2);
            weight += w;
            sum += w * s.up;
        }
        if (nearest > kReach * kReach) continue;
        height(eye.lens.x + a * ex - b * ey, eye.lens.y + a * ey + b * ex,
               static_cast<float>(ground[0] + ground[1] * a + ground[2] * b + sum / weight));
    }
    finish();
    return votes_;
}

} // namespace miles::offroad
