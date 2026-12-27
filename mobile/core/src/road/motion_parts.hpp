#ifndef MILES_ROAD_MOTION_PARTS_HPP
#define MILES_ROAD_MOTION_PARTS_HPP

/// Small helpers of MotionFilter. Nothing here allocates memory.

#include "motion_estimator.hpp"
#include <array>
#include <cmath>

namespace miles::motion {

/// Share of a new value in a low-pass filter with time constant `time`.
inline double share(double dt, double time) { return 1 - std::exp(-dt / time); }

/// Turn from camera axes to the level frame (rows = level axes in camera axes).
class Level {
public:
    void set(const V3& mean_force);
    V3   toLevel(const V3& v) const { return {x_.dot(v), y_.dot(v), z_.dot(v)}; }
    V3   toCamera(const V3& v) const { return v.x * x_ + v.y * y_ + v.z * z_; }
private:
    V3 x_{1, 0, 0}, y_{0, 1, 0}, z_{0, 0, 1};
};

/**
 * Decides from vibration, estimated speed and GPS whether the car stands, and
 * notices from the first push when it leaves.
 */
class Standstill {
public:
    /// `gps_speed` is the last fix brought forward to now.
    struct Hints { double speed, speed_sigma, accel, gps_speed; bool gps_fresh; };

    void   reset() { *this = Standstill(); }
    /// `along` is the force in the driving direction including gravity.
    void   sample(const V3& force, const V3& turn, double along, double dt);
    /// Call about ten times per second. True while standing.
    bool   decide(const Hints& h, double dt);
    bool   standing() const { return standing_; }
    /// True if the last period may be used to level the filter.
    bool   quiet() const { return stood_ > 1 && std::fabs(pushed_) < 0.04; }
    /// A standing car does not turn: somebody moves the phone.
    bool   disturbed() const { return standing_ && turned_.norm() > 0.06; }
    double startSpeed() const { return pushed_; }   ///< Gained since the car began to move [m/s]

private:
    V3     f_mean_, w_mean_;
    V3     w_rest_, turned_;                        ///< Offset of the gyroscope; turned within about the last second [rad]
    double f_var_ = 1, w_var_ = 1;
    double f_calm_ = 0.12, w_calm_ = 0.003;         ///< Usual vibration of this car when it stands
    double level_ = 0, pushed_ = 0;
    double calm_time_ = 0, silent_time_ = 0, stood_ = 0;
    double left_ = 1e9;                             ///< Time since the car began to move [s]
    bool   begun_ = false, standing_ = false;
};

/**
 * Nose-down angle of the body relative to the road. Fast parts come from the
 * gyroscope; slow ones cannot be told from a change of the gradient, so they
 * follow the usual lean while braking and accelerating.
 */
class BodyPitch {
public:
    /// Back to the lean of a car that accelerates like this [m/s²].
    void   reset(double accel = 0);
    void   sample(double nose_up_rate, double accel, double dt);
    double angle() const { return angle_; }
private:
    double angle_ = 0, trend_ = 0;
};

/// What at() returns, kept for a few seconds: pictures and GPS fixes are
/// always older than the newest inertial sample.
struct Moment {
    Time   t = 0;
    double speed = 0, speed_var = 0, accel = 0, lateral = 0, yaw_rate = 0, pitch = 0;
    double slope = 0, course = 0, height = 0, lat = 0, lon = 0;
    bool   standing = false;
};

class History {
public:
    void   clear() { count_ = 0; }
    bool   empty() const { return count_ == 0; }
    void   add(const Moment& m);
    /// Interpolated; clamped to the time that is covered.
    Moment at(Time t) const;
    const Moment& last() const { return ring_[(head_ + kSize - 1) % kSize]; }
    /// An error that was found now has been there a moment ago too. Without this
    /// a late GPS fix would correct it a second time.
    void   shift(double speed, double course, double height);
private:
    static constexpr size_t kSize = 512;
    const Moment& get(size_t i) const { return ring_[(head_ + kSize - count_ + i) % kSize]; }
    std::array<Moment, kSize> ring_{};
    size_t head_ = 0, count_ = 0;
};

/// Position between GPS fixes and in tunnels.
class Position {
public:
    void   reset() { *this = Position(); }
    bool   known() const { return known_; }
    void   move(double speed, double course, double dt);
    void   fix(double lat, double lon, double accuracy, double speed, double course, double age);
    double lat = 0, lon = 0, sigma = 0;        ///< Degrees; metres
private:
    bool   known_ = false;
    int    refused_ = 0;
};

} // namespace miles::motion

#endif
