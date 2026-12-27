#ifndef ADAS_PLANNING_TRACK_HPP
#define ADAS_PLANNING_TRACK_HPP

/**
 * @file Track.hpp
 * @brief Objects as the planner sees them: extents along the road axes plus a
 *        short-term prediction, and where they meet the path of the ego vehicle.
 *
 * Lateral conflicts are precomputed once per cycle as a bit mask over time
 * (bit i = "shares our corridor at i * 0.1 s"). "Is it in the way at time t",
 * "when does it get in the way" and "when is it gone" are then bit operations.
 */

#include "data/DataModels.hpp"
#include "world/RoadMath.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace adas::planning {

constexpr float32 kGridStep = 0.1f;   ///< [s]
constexpr int     kGridSize = 64;     ///< 6.4 s

using EgoPath  = std::array<float32, kGridSize>;   ///< Lateral ego position d at i * kGridStep
using TimeMask = uint64;

constexpr float32 kHalfEgoLength = 0.5f * kEgoLength;
constexpr float32 kHalfEgoWidth  = 0.5f * kEgoWidth;

/// Lateral clearance below which an object counts as being in our way.
constexpr float32 kVehicleClearance    = 0.30f;
constexpr float32 kPedestrianClearance = 0.70f;
/// The same for the collision check: contact is really about to happen.
constexpr float32 kTightVehicleClearance    = 0.10f;
constexpr float32 kTightPedestrianClearance = 0.35f;

struct Track {
    uint32      id       = 0;
    ObjectClass class_id = ObjectClass::CAR;
    float32     s        = 0.0f;
    float32     d        = 0.0f;
    float32     v        = 0.0f;   ///< Along s
    float32     a        = 0.0f;   ///< Along s
    float32     v_lat    = 0.0f;   ///< Along d
    float32     half_s   = 0.0f;   ///< Half extent along the road, orientation included
    float32     half_d   = 0.0f;   ///< Half extent across the road
    int         lane        = -1;
    int         target_lane = -1;
    int         indicator   = 0;
    boolean     crossing    = false;   ///< Moves across the road, not along a lane

    struct Motion { float32 s, v, a; };

    /// Constant velocity, except that a braking object keeps braking for up to
    /// `brake_time` seconds (by default until it stands).
    Motion at(float32 t, float32 brake_time = 1.0e3f) const {
        if (a > -0.3f || v <= 0.0f) return { s + v * t, v, t > 0.0f ? 0.0f : a };
        const float32 t_brake = std::min({ t, brake_time, v / -a });
        const float32 v_end   = std::max(0.0f, v + a * t_brake);
        const boolean still_braking = t_brake >= t && v_end > 0.0f;
        return { s + 0.5f * (v + v_end) * t_brake + v_end * (t - t_brake), v_end,
                 still_braking ? a : 0.0f };
    }

    float32 lateralAt(float32 t) const {
        if (crossing) return d + v_lat * t;

        const boolean changing = target_lane >= 0 && target_lane != lane;
        if (std::abs(v_lat) < 0.1f) return d;

        const float32 goal   = laneCenter(changing ? target_lane : (lane >= 0 ? lane : nearestLane(d)));
        const boolean toward = (goal - d) * v_lat > 0.0f;
        if (!toward) {
            // Drifting out of its lane without a declared target. Do not extrapolate that for ever.
            return d + v_lat * std::min(t, 2.0f);
        }
        // A lane change has just begun while it is still slow: assume it picks up.
        const float32 speed = changing ? std::max(std::abs(v_lat), 0.8f) : std::abs(v_lat);
        // It has to roll to get across: one that brakes to a standstill stays between the lanes.
        const float32 move  = std::min({ speed * t, std::abs(goal - d), 0.25f * (at(t).s - s) });
        return d + (goal > d ? move : -move);
    }

    float32 rear()  const { return s - half_s; }
    float32 front() const { return s + half_s; }
};

inline Track makeTrack(const ObjectData& o) {
    const float32 c = std::abs(std::cos(o.yaw));
    const float32 n = std::abs(std::sin(o.yaw));

    Track t;
    t.id          = o.id;
    t.class_id    = o.class_id;
    t.s           = o.s;
    t.d           = o.d;
    t.v           = std::max(o.speed, 0.0f);
    t.a           = o.accel;
    t.v_lat       = o.lateral_speed;
    t.half_s      = 0.5f * (c * o.length + n * o.width);
    t.half_d      = 0.5f * (n * o.length + c * o.width);
    t.lane        = o.lane;
    t.target_lane = o.target_lane;
    t.indicator   = o.indicator;
    t.crossing    = o.class_id == ObjectClass::PEDESTRIAN || n > 0.7f;
    return t;
}

/// Does the object take part in lane traffic in this lane now or shortly?
inline boolean usesLane(const Track& t, int lane) {
    if (t.crossing) return false;
    return t.lane == lane || t.target_lane == lane ||
           std::abs(t.d - laneCenter(lane)) < t.half_d + kHalfEgoWidth + kVehicleClearance;
}

/// When a vehicle that has announced a change to another lane will be out of
/// this one [s from now]; far in the future for everybody else.
inline float32 leavesLaneAt(const Track& t, int lane) {
    constexpr float32 kNever = 1e6f, kIndicating = 1.0f, kTypicalSpeed = 0.8f;
    if (t.target_lane < 0 || t.target_lane == lane || t.v < 3.0f) return kNever;
    const float32 out_of_way = t.half_d + kHalfEgoWidth + kVehicleClearance - std::abs(t.d - laneCenter(lane));
    const float32 speed      = std::abs(t.v_lat);
    return std::max(0.0f, out_of_way) / std::max(speed, kTypicalSpeed) + (speed < 0.1f ? kIndicating : 0.0f);
}

inline float32 clearanceFor(const Track& t, boolean tight) {
    if (t.class_id == ObjectClass::PEDESTRIAN) {
        return tight ? kTightPedestrianClearance : kPedestrianClearance;
    }
    return tight ? kTightVehicleClearance : kVehicleClearance;
}

inline TimeMask corridorMask(const Track& t, const EgoPath& path, float32 clearance) {
    const float32 reach = t.half_d + kHalfEgoWidth + clearance;
    TimeMask mask = 0;
    for (int i = 0; i < kGridSize; ++i) {
        const float32 offset = t.lateralAt(static_cast<float32>(i) * kGridStep) - path[static_cast<size_t>(i)];
        if (std::abs(offset) < reach) mask |= TimeMask{1} << i;
    }
    return mask;
}

/// The mask as seen from grid step i. Beyond the horizon the last known bit continues.
inline TimeMask maskFrom(TimeMask mask, int i) {
    if (i <= 0) return mask;
    if (i >= kGridSize) i = kGridSize - 1;
    const TimeMask tail = (mask >> (kGridSize - 1)) ? ~(~TimeMask{0} >> i) : 0;
    return (mask >> i) | tail;
}

/// Bits [from, to] in grid steps, clipped to the horizon.
inline TimeMask windowMask(float32 from_s, float32 to_s) {
    const int lo = std::clamp(static_cast<int>(std::floor(from_s / kGridStep)), 0, kGridSize - 1);
    const int hi = std::clamp(static_cast<int>(std::ceil(to_s / kGridStep)), lo, kGridSize - 1);
    return (~TimeMask{0} << lo) & (~TimeMask{0} >> (kGridSize - 1 - hi));
}

/// Index of the lowest set bit, kGridSize if there is none.
inline int firstBit(TimeMask mask) {
    int i = 0;
    while (i < kGridSize && !(mask >> i & 1u)) ++i;
    return i;
}

} // namespace adas::planning

#endif // ADAS_PLANNING_TRACK_HPP
