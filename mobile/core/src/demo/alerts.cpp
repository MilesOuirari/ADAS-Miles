#include "alerts.hpp"
#include <algorithm>
#include <cmath>

namespace miles::demo {
namespace {

constexpr float kReaction = 1.0f;       ///< [s]
constexpr float kFirm     = 3.0f;       ///< Braking that deserves a warning [m/s²]
constexpr float kHard     = 5.0f;
constexpr float kKeep     = 1.2f;       ///< Shown this long after the reason has gone [s]

/// Steady braking that keeps a metre of distance if the driver reacts only after a second [m/s²].
float brakingNeeded(const Track& o, const EgoMotion& ego) {
    const float own = ego.speed, other = std::max(own + o.vx, 0.0f), slows = std::max(-(o.ax + ego.accel), 0.0f);
    const float gap = o.x - 1.0f - own * kReaction;
    // Steady speed: match it. Braking: expect a stop.
    const float steady_gap = gap + other * kReaction, closing = std::max(own - other, 0.0f);
    float needed = steady_gap > 0 ? closing * closing / (2 * steady_gap) : closing > 0 ? 99.0f : 0.0f;
    if (slows > 0.8f) {
        const float room = gap + other * other / (2 * slows);
        needed = std::max(needed, room > 0 ? own * own / (2 * room) : 99.0f);
    }
    return needed;
}

} // namespace

void Alerts::update(LiveState& s, float dt) {
    const float speed = s.ego.speed;
    const Track* worst = nullptr;
    float needed = 0;
    for (const Track& o : s.tracks) {
        if (!o.in_path || !o.reliable || speed < 3.5f || o.vx > -0.5f) continue;
        const float b = brakingNeeded(o, s.ego);
        if (b > needed) { needed = b; worst = &o; }
    }
    firm_ = needed >= kFirm ? firm_ + dt : 0;
    hard_ = needed >= kHard ? hard_ + dt : 0;

    calm_ += dt;
    if (worst && firm_ > 0.5f) {
        const AlertKind kind = worst->cls == ObjClass::PERSON ? AlertKind::PERSON_AHEAD : AlertKind::CLOSING_IN;
        if (shown_.kind != kind) { ++shown_.serial; shown_.since = s.t; shown_.level = AlertLevel::CAUTION; }
        if (hard_ > 0.15f) shown_.level = AlertLevel::CRITICAL;
        shown_.kind  = kind;
        shown_.track = worst->id;
        calm_ = 0;
    } else if (calm_ > kKeep) {
        shown_ = {AlertKind::NONE, AlertLevel::NONE, shown_.serial, 0, 0};
    }
    s.alert = shown_;
}

} // namespace miles::demo
