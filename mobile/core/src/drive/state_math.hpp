#ifndef MILES_DRIVE_STATE_MATH_HPP
#define MILES_DRIVE_STATE_MATH_HPP

/// @file state_math.hpp
/// @brief Moves a state in time: forward from the last picture, or between two recorded ones.

#include "miles/types.hpp"

namespace miles {

/// Where the road user will be after `dt` seconds (up to about one, may be negative).
void advance(Track& o, float dt);

/// The same with the movement of the own car at both times: its own braking since then counts
/// at once, and a vehicle that brakes comes to a stop instead of rolling back.
void advance(Track& o, float dt, const EgoMotion& then, const EgoMotion& now);

/// The same markings seen after driving on for `dt` seconds.
void advance(LaneState& lanes, float speed, float yaw_rate, float dt);

/// State between `a` (share = 0) and `b` (share = 1). Road users that exist in
/// only one of them appear or disappear half way.
void interpolate(const LiveState& a, const LiveState& b, float share, LiveState& out);

} // namespace miles

#endif
