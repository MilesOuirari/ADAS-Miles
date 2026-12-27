#ifndef MILES_DRIVE_BRAKING_HPP
#define MILES_DRIVE_BRAKING_HPP

namespace miles {

/// Own car and something ahead on the same path, along the road.
struct Approach {
    float gap;               ///< [m]
    float speed, accel;      ///< Own car
    float other_speed, other_accel;
};

/**
 * How hard the driver must brake, steadily and after `reaction` seconds, to keep
 * a short distance to the thing ahead [m/s²]. 0 = not at all. Until then both go
 * on as now; a braking vehicle ahead brakes on until it stands.
 */
float brakingNeeded(const Approach& a, float reaction);

} // namespace miles

#endif
