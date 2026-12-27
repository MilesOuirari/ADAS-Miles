#ifndef ADAS_WORLD_TRAFFIC_MODEL_HPP
#define ADAS_WORLD_TRAFFIC_MODEL_HPP

/**
 * @file TrafficModel.hpp
 * @brief Driver model shared by everything on wheels: car following, braking
 *        distances, lateral motion. Pure functions, no world state.
 */

#include "core/TypeDefs.hpp"
#include <algorithm>
#include <cmath>
#include <random>

namespace adas::traffic {

constexpr float32 kMaxBrake     = 9.0f;   ///< Dry road, any vehicle [m/s²]
constexpr float32 kSafetyMargin = 0.6f;   ///< Bumper distance that is never given up [m]
constexpr float32 kNoLimit      = 1e3f;   ///< "This constraint does not apply" as an acceleration

// ─── Random numbers ────────────────────────────────────────────────────────

/// std::mt19937 with distributions that are identical on every platform,
/// which the standard library ones are not.
class Rng {
public:
    void seed(uint32 value) { engine_.seed(value); }

    float32 uniform(float32 lo, float32 hi) {
        return lo + (hi - lo) * static_cast<float32>(bits() >> 8) / 16777216.0f;
    }
    int     index(int n)       { return static_cast<int>(bits() % static_cast<uint32>(n)); }
    boolean chance(float32 p)  { return uniform(0.0f, 1.0f) < p; }
    uint32  bits()             { return static_cast<uint32>(engine_()); }

private:
    std::mt19937 engine_;
};

// ─── Driver ────────────────────────────────────────────────────────────────

struct Driver {
    float32 desired_speed = 30.0f;   ///< On a free, straight road [m/s]
    float32 max_accel     = 1.5f;    ///< IDM a [m/s²]
    float32 comfort_decel = 2.0f;    ///< IDM b [m/s²]
    float32 headway       = 1.4f;    ///< IDM T [s]
    float32 min_gap       = 2.0f;    ///< IDM s0 [m]
    float32 politeness    = 0.25f;   ///< MOBIL p
    float32 threshold     = 0.15f;   ///< MOBIL minimum advantage [m/s²]
    float32 change_time   = 3.4f;    ///< Duration of a lane change at speed [s]
    float32 max_slope     = 0.20f;   ///< Steepest lateral/longitudinal speed ratio
    float32 lane_offset   = 0.0f;    ///< Where in the lane this driver likes to be [m]
    int     home_lane     = 3;       ///< Keeps right until this lane, no further
};

/// Acceleration towards the desired speed v0 with nobody ahead.
inline float32 freeRoadAccel(float32 v, float32 v0, const Driver& driver) {
    if (v0 < 0.05f) return v > 0.0f ? -driver.comfort_decel : 0.0f;
    if (v <= v0) {
        const float32 r = v / v0;
        return driver.max_accel * (1.0f - r * r * r * r);
    }
    return -driver.comfort_decel *
           (1.0f - std::pow(v0 / v, 4.0f * driver.max_accel / driver.comfort_decel));
}

/**
 * Intelligent Driver Model (the "improved" variant by Treiber and Kesting, in
 * which the headway T is really reached at the desired speed).
 *
 * `gap` is bumper to bumper. Contact or overlap yields full braking.
 */
inline float32 followAccel(float32 v, float32 v0, float32 gap, float32 v_lead, const Driver& driver) {
    if (gap <= 0.1f) return -kMaxBrake;

    const float32 dynamic = v * driver.headway +
        v * (v - v_lead) / (2.0f * std::sqrt(driver.max_accel * driver.comfort_decel));
    const float32 z    = (driver.min_gap + std::max(0.0f, dynamic)) / gap;
    const float32 free = freeRoadAccel(v, v0, driver);

    float32 a;
    if (z >= 1.0f) {
        a = std::min(free, 0.0f) + driver.max_accel * (1.0f - z * z);
    } else if (free <= 1e-3f) {
        a = free;
    } else {
        a = free * (1.0f - std::pow(z, 2.0f * driver.max_accel / free));
    }
    return std::clamp(a, -kMaxBrake, driver.max_accel);
}

/**
 * Upper bound of the acceleration that still allows avoiding a collision if
 * the leader starts braking with kMaxBrake right now (Krauss' safe speed).
 *
 * As long as every vehicle respects it and every new leader/follower pair
 * starts out satisfying it, no rear-end collision is possible.
 */
inline float32 safeAccel(float32 v, float32 gap, float32 v_lead, float32 dt) {
    const float32 b_dt   = kMaxBrake * dt;
    const float32 room   = std::max(0.0f, gap - kSafetyMargin);
    const float32 v_safe = std::sqrt(b_dt * b_dt + v_lead * v_lead + 2.0f * kMaxBrake * room) - b_dt;
    return (v_safe - v) / dt;
}

/// Constant deceleration needed to stop within `distance`.
inline float32 requiredDecel(float32 v, float32 distance) {
    return v * v / (2.0f * std::max(distance, 0.05f));
}

inline float32 stoppingDistance(float32 v, float32 decel) { return v * v / (2.0f * decel); }

// ─── Lateral motion ────────────────────────────────────────────────────────

/// Quintic blend 0 → 1 with zero velocity and acceleration at both ends.
inline float32 blend(float32 u) { return u * u * u * (u * (6.0f * u - 15.0f) + 10.0f); }
constexpr float32 kBlendPeakSlope = 1.875f;

/// Road needed for a lateral move at speed v: by time when fast, by steering angle when slow.
inline float32 lateralMoveLength(float32 v, float32 offset, const Driver& driver) {
    return std::max(v * driver.change_time, std::fabs(offset) * kBlendPeakSlope / driver.max_slope);
}

// ─── Occupancy of the main road ────────────────────────────────────────────

constexpr uint32 laneBit(int lane) { return 1u << static_cast<uint32>(lane); }

/// What other road users see of a vehicle on the main road or on a ramp lane.
struct Body {
    uint32  id          = 0;         ///< 0 = the ego vehicle
    float32 s           = 0.0f;
    float32 d           = 0.0f;
    float32 speed       = 0.0f;
    float32 accel       = 0.0f;
    float32 half_length = 0.0f;
    float32 half_width  = 0.0f;
    float32 desired     = 0.0f;      ///< Current desired speed [m/s]
    uint32  lanes       = 0;         ///< Bit mask of occupied lanes
    uint32  claims      = 0;         ///< Occupied lanes plus those it signals to enter
    Driver  driver;

    float32 front() const { return s + half_length; }
    float32 rear()  const { return s - half_length; }
};

} // namespace adas::traffic

#endif // ADAS_WORLD_TRAFFIC_MODEL_HPP
