#ifndef MILES_DRIVE_BRAKING_HPP
#define MILES_DRIVE_BRAKING_HPP

#include "miles/types.hpp"

namespace miles {

/// Own car and something ahead on the same path, along the road.
struct Approach {
    float gap;               ///< [m]
    float speed, accel;      ///< Own car
    float other_speed, other_accel;
};

/// The own car and a road user ahead as measured. Whatever is not known about the own car counts as 0.
Approach approach(const Track& o, const EgoMotion& ego);

/// Whether the own speed is known well enough to judge by it.
bool speedSure(const EgoMotion& ego);

/**
 * How hard the driver must brake, steadily and after `reaction` seconds, to keep
 * a short distance to the thing ahead [m/s²]. 0 = not at all. Until then both go
 * on as now; a braking vehicle ahead brakes on until it stands.
 */
float brakingNeeded(const Approach& a, float reaction);

} // namespace miles

#endif
