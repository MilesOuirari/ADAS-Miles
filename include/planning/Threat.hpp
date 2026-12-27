#ifndef ADAS_PLANNING_THREAT_HPP
#define ADAS_PLANNING_THREAT_HPP

/**
 * @file Threat.hpp
 * @brief Collision assessment shared by the automatic emergency brake (planner)
 *        and the collision warning (HUD).
 *
 * Deliberately independent of the comfort law: it only asks whether driving on
 * at the current speed along the planned path ends in contact, and if so, how
 * hard we would have to brake to prevent it.
 */

#include "planning/CarFollowing.hpp"
#include "planning/Track.hpp"

namespace adas::planning {

struct Threat {
    float32 decel     = 0.0f;     ///< Required deceleration [m/s²], 0 = no threat
    float32 ttc       = kNoTtc;   ///< [s]
    uint32  object_id = 0;
    boolean crossing  = false;
};

struct TimeWindow { float32 from, to; };

/// When the ego vehicle is level with a crossing object, driving on at speed v and
/// possibly accelerating by up to `eager`.
inline TimeWindow passingTime(const Track& t, float32 ego_s, float32 v, float32 eager) {
    const float32 to_reach = std::max(t.rear() - (ego_s + kHalfEgoLength), 0.0f);
    const float32 to_leave = std::max(t.front() - (ego_s - kHalfEgoLength), 0.0f);
    const float32 arrive   = eager > 0.0f
        ? (std::sqrt(v * v + 2.0f * eager * to_reach) - v) / eager
        : to_reach / std::max(v, 0.1f);
    return { arrive, to_leave / std::max(v, 1.0f) };
}

/// @param tight Corridor mask of the object with the tight clearance.
inline Threat assessThreat(const Track& t, TimeMask tight, float32 ego_s, float32 v) {
    constexpr float32 kReserve = 1.0f;    // [m] we want to be left with
    constexpr float32 kDelay   = 0.15f;   // [s] until full deceleration

    Threat threat;
    const float32 gap = t.rear() - (ego_s + kHalfEgoLength);
    if (tight == 0 || v < 0.5f || gap < 0.0f) return threat;   // alongside: braking is no remedy

    if (t.crossing) {
        const TimeWindow pass = passingTime(t, ego_s, v, 0.0f);
        if ((tight & windowMask(pass.from - 0.3f, pass.to + 0.3f)) == 0) return threat;
        threat.decel = requiredDecel(gap - kReserve, v, 0.0f, 0.0f, kDelay);
        threat.ttc   = pass.from;
    } else {
        int contact = -1;
        for (int i = 0; i < kGridSize && contact < 0; ++i) {
            const float32 time = static_cast<float32>(i) * kGridStep;
            const float32 lead = t.at(time).s;
            const float32 ego  = ego_s + v * time;
            const boolean level = lead - t.half_s <= ego + kHalfEgoLength &&
                                  lead + t.half_s >= ego - kHalfEgoLength;
            if (level && (tight >> i & 1u)) contact = i;
        }
        if (contact < 0) return threat;
        threat.decel = requiredDecel(gap - kReserve, v, t.v, t.a, kDelay);
        threat.ttc   = static_cast<float32>(contact) * kGridStep;
    }
    threat.object_id = t.id;
    threat.crossing  = t.crossing;
    return threat;
}

} // namespace adas::planning

#endif // ADAS_PLANNING_THREAT_HPP
