#ifndef MILES_MOTION_HPP
#define MILES_MOTION_HPP

#include "miles/types.hpp"
#include <memory>

namespace miles {

struct GpsFix {
    Time   t = 0;
    double lat = 0, lon = 0;
    float  altitude = 0, speed = 0, heading = 0;      ///< [m], [m/s], [rad] clockwise from north
    float  accuracy = kInf, speed_accuracy = kInf;    ///< One standard deviation
    bool   has_speed = false, has_heading = false, has_altitude = false;
};

/**
 * Fuses GPS, accelerometer, gyroscope and barometer into the own movement.
 *
 * Inertial samples use axes fixed to the camera: x along the viewing direction,
 * y right, z DOWN in the picture. A phone at rest measures about -9.81 m/s² on z.
 * The mount need not be straight: the angles are estimated.
 */
class MotionFilter {
public:
    MotionFilter();
    ~MotionFilter();

    void reset();
    void pushImu(Time t, const Vec3& accel, const Vec3& gyro);   ///< 50 to 200 per second
    void pushGps(const GpsFix& fix);
    void pushPressure(Time t, float hpa);

    /// Movement at time `t`, extrapolated at most 0.5 s. Bridges GPS gaps such as
    /// tunnels; speed_sigma grows accordingly.
    EgoMotion at(Time t) const;

    /// Mount angles from gravity and acceleration: a start value for the calibration.
    bool mountAngles(float& pitch, float& roll) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
