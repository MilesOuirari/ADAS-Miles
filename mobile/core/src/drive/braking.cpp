#include "braking.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float kMargin     = 1.0f;      ///< Distance that should remain [m]
constexpr float kImpossible = 99.0f;
constexpr float kAccelNoise = 0.6f;      ///< Measured acceleration of others below this counts as none

/// Moves something for `t` seconds; brakes end at standstill.
void drive(float& speed, float accel, float t, float& way) {
    if (accel < 0 && speed >= 0) t = std::min(t, speed / -accel);
    way = speed * t + 0.5f * accel * t * t;
    speed += accel * t;
}

} // namespace

bool speedSure(const EgoMotion& e) { return std::isfinite(e.speed) && e.speed_sigma < 3; }

Approach approach(const Track& o, const EgoMotion& ego) {
    const bool  known = speedSure(ego);
    const float accel = known && std::isfinite(ego.accel) ? ego.accel : 0, push = (std::isfinite(o.ax) ? o.ax : 0) + accel;
    Approach a{};
    a.gap = o.x;
    a.speed = known ? ego.speed : std::max(0.0f, -o.vx);
    a.accel = std::min(accel, 1.0f);
    a.other_speed = a.speed + o.vx;
    a.other_accel = std::clamp(push > 0 ? std::max(0.0f, push - kAccelNoise) : std::min(0.0f, push + kAccelNoise), -9.0f, 1.5f);
    return a;
}

float brakingNeeded(const Approach& a, float reaction) {
    float own = a.speed, other = a.other_speed, own_way = 0, other_way = 0;
    drive(own, a.accel, reaction, own_way);
    drive(other, a.other_accel, reaction, other_way);
    const float gap = a.gap - kMargin + other_way - own_way;
    if (own <= 0 && gap > -kMargin) return 0;            // the brakes are enough as they are
    if (gap <= 0) return kImpossible;

    const float closing = own - other;
    float needed;
    if (a.other_accel < 0 && other > 0) {
        // Either the speeds become equal while the other still moves, or both stop.
        const float brakes = -a.other_accel;
        if (closing > 0 && 2 * gap / closing <= other / brakes) needed = brakes + closing * closing / (2 * gap);
        else needed = own * own / (2 * (gap + other * other / (2 * brakes)));
    } else {
        needed = closing > 0 ? closing * closing / (2 * gap) - std::max(0.0f, a.other_accel) : 0;
    }
    return std::clamp(needed, 0.0f, kImpossible);
}

} // namespace miles
