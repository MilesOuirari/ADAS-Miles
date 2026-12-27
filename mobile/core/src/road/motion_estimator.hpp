#ifndef MILES_ROAD_MOTION_ESTIMATOR_HPP
#define MILES_ROAD_MOTION_ESTIMATOR_HPP

/**
 * @file motion_estimator.hpp
 * @brief Kalman filter behind MotionFilter.
 *
 * Inertial samples are first turned into the LEVEL frame: x along the camera
 * but horizontal, y right, z down. That fixed turn is found from gravity at the
 * start, so all remaining angles are small. The car then has an attitude
 * (NOSE, BANK) and drives in a direction (UP, SIDE) of this frame, which differs
 * from its x axis because neither the phone nor the first road was straight.
 */

#include "miles/types.hpp"
#include <array>

namespace miles::motion {

struct V3 {
    double x = 0, y = 0, z = 0;
    double dot(const V3& o) const { return x * o.x + y * o.y + z * o.z; }
    double norm() const;
};
inline V3 operator+(const V3& a, const V3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(double k, const V3& a) { return {k * a.x, k * a.y, k * a.z}; }
V3 cross(const V3& a, const V3& b);

enum State : int {
    SPEED,      ///< Along the road, negative when reversing [m/s]
    NOSE,       ///< Pitch of the level frame, positive = nose up [rad]
    BANK,       ///< Roll of the level frame, positive = right side down [rad]
    UP,         ///< Driving direction above the x axis of the level frame [rad]
    SIDE,       ///< Driving direction to the right of that axis [rad]
    PULL,       ///< Offset of the accelerometer along the driving direction [m/s²]
    BIAS_X, BIAS_Y, BIAS_Z,   ///< Of the gyroscope [rad/s]
    COURSE,     ///< Clockwise from north, not wrapped [rad]
    HEIGHT,     ///< [m]
    BARO,       ///< Barometric minus true height [m]
    GPS_HEIGHT, ///< GPS minus true height [m]
    LAG,        ///< Age of a GPS measurement when it is stamped [s]
    STATES
};

constexpr double kGravity = 9.81;

class Estimator {
public:
    /// One non-zero element of a measurement row.
    struct Term { int state; double factor; };

    /// Starts level, with everything unknown that cannot be known yet.
    void start();
    /// New phone position: attitude and driving direction are unknown again.
    void newMount();
    /// The phone was turned by these angles (signs of CameraPose), the car was not.
    void turnMount(double pitch, double yaw, double sigma_pitch, double sigma_yaw);

    /// Moves the state by one inertial sample (level frame). `dt` in seconds.
    void move(const V3& force, const V3& turn, double dt);
    /// Lets the uncertainty follow; call every few samples with the time since the last call.
    void spread(double dt);
    /// Time without inertial data: speed and attitude may have changed.
    void coast(double dt);

    /// Applies one scalar measurement; `residual` = measured minus expected.
    void correct(const Term* terms, int count, double residual, double sigma);
    template <int C> void correct(const Term (&terms)[C], double residual, double sigma) { correct(terms, C, residual, sigma); }
    /// Expected spread of the residual without measurement noise.
    double sigmaOf(const Term* terms, int count) const;

    void measureSideways(const V3& force, const V3& turn, double sigma);
    void measureStanding(const V3& force, const V3& turn);
    void assumeSlope(double slope, double sigma);

    double  operator[](State s) const { return x_[s]; }
    void    set(State s, double value, double sigma);   ///< Forgets what was correlated
    double  sigma(State s) const;
    void    widen(State s, double sigma);               ///< Adds uncertainty

    /// False once an angle has left the range these equations are made for, for
    /// example because somebody shook the phone. Only start() helps then.
    bool    healthy() const;

    V3      upward() const;                 ///< Unit vector in the level frame
    V3      forward() const;                ///< Driving direction in the level frame
    V3      sideward() const;               ///< Horizontal, to the right of the driving direction
    double  climb() const { return upward().dot(forward()); }   ///< Sine of the angle of the driving direction
    double  climbSigma() const;

    double  gravity = kGravity;             ///< As the accelerometer shows it
    double  accel = 0;                      ///< Of the last sample, along the road [m/s²]
    double  course_rate = 0;                ///< Of the last sample [rad/s]
    double  climb_rate = 0;                 ///< Of the last sample [1/s]

private:
    void refresh();

    std::array<double, STATES> x_{};
    double p_[STATES][STATES] = {};
    // Of the current state
    double sn_ = 0, cn_ = 1, sb_ = 0, cb_ = 1, su_ = 0, cu_ = 1, ss_ = 0, cs_ = 1;
    V3     force_, turn_;                   // Mean since the last spread()
    double summed_ = 0;
};

} // namespace miles::motion

#endif
