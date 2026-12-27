#ifndef ADAS_WORLD_ROAD_MATH_HPP
#define ADAS_WORLD_ROAD_MATH_HPP

/**
 * @file RoadMath.hpp
 * @brief Lane layout constants and queries on RoadGeometry.
 */

#include "data/DataModels.hpp"
#include <algorithm>
#include <cmath>

namespace adas {

// ─── Lane layout: one carriageway, four lanes, everyone drives +s ──────────
//
//      d = -7      -3.5       0       3.5       7        10.5
//        ┃ lane 0  ┆ lane 1  ┆ lane 2 ┆ lane 3  ┃  ramp   ┃
//        ┃ -5.25   ┆ -1.75   ┆ +1.75  ┆ +5.25   ┆  +8.75  ┃
//
// Right-hand traffic: lane 3 is the slow lane, lane 0 the overtaking lane.

constexpr float32 kLaneWidth       = 3.5f;
constexpr int     kNumLanes        = 4;
constexpr float32 kLaneCenter[kNumLanes] = { -5.25f, -1.75f, 1.75f, 5.25f };
constexpr float32 kRoadHalfWidth   = 7.0f;
constexpr int     kEgoDefaultLane  = 2;
constexpr int     kRampLane        = 4;       ///< Lane index of an on-ramp acceleration lane
constexpr float32 kRampLaneCenter  = 8.75f;
constexpr float32 kRampReach       = 200.0f;  ///< An on-ramp is visible this far before its acceleration lane [m]

/// Centre of lane 0..3 or kRampLane.
inline float32 laneCenter(int lane) {
    return lane == kRampLane ? kRampLaneCenter
                             : kLaneCenter[std::clamp(lane, 0, kNumLanes - 1)];
}

/// Lane (0..3) whose centre is closest to d.
inline int nearestLane(float32 d) {
    return std::clamp(static_cast<int>(std::floor((d + kRoadHalfWidth) / kLaneWidth)), 0, kNumLanes - 1);
}

/// Centreline sample at s, linearly interpolated, clamped to the window.
inline RoadSample sampleRoad(const RoadGeometry& road, float32 s) {
    if (road.count == 0) { RoadSample r; r.s = s; r.y = s; return r; }
    const float32 f = std::clamp((s - road.samples[0].s) / kRoadSampleStep,
                                 0.0f, static_cast<float32>(road.count - 1));
    const size_t  i = std::min(static_cast<size_t>(f), road.count - 1);
    const size_t  j = std::min(i + 1, road.count - 1);
    const float32 t = f - static_cast<float32>(i);
    const RoadSample& a = road.samples[i];
    const RoadSample& b = road.samples[j];
    const auto mix = [t](float32 p, float32 q) { return p + (q - p) * t; };
    return { mix(a.s, b.s), mix(a.x, b.x), mix(a.y, b.y),
             mix(a.heading, b.heading), mix(a.curvature, b.curvature) };
}

struct PlanePose { float32 x = 0.0f, y = 0.0f, heading = 0.0f; };

/// (s, d) → plane position and road heading there.
inline PlanePose roadToPlane(const RoadGeometry& road, float32 s, float32 d) {
    const RoadSample c = sampleRoad(road, s);
    return { c.x + d * std::cos(c.heading), c.y - d * std::sin(c.heading), c.heading };
}

} // namespace adas

#endif // ADAS_WORLD_ROAD_MATH_HPP
