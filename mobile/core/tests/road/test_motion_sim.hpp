#ifndef MILES_TESTS_MOTION_SIM_HPP
#define MILES_TESTS_MOTION_SIM_HPP

/// A car with a phone in it, for the tests of MotionFilter: exact truth and
/// sensors with the errors of real phones. Axes as in motion.hpp.

#include "miles/motion.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <random>
#include <vector>

namespace sim {

constexpr double kPi = 3.14159265358979323846, kG = 9.81;
inline double rad(double deg) { return deg * kPi / 180; }

struct Setup {
    // Mount: camera looking down, to the right, turned clockwise [rad]
    double pitch = 0.05, yaw = 0, roll = 0;
    double rate = 100;                        ///< Inertial samples per second
    // Sensor errors
    double accel_noise = 0.08, gyro_noise = 0.002, vibration = 0.6;   ///< [m/s²], [rad/s], [m/s²] at 30 m/s
    miles::Vec3 accel_bias{0.1f, -0.08f, 0.1f}, gyro_bias{0.004f, -0.006f, 0.005f};
    double range = 78;                        ///< Accelerometer clips here [m/s²]
    // GPS
    double gps_lag = 0.15, gps_late = 0.2;    ///< Stamped too late by; delivered after the stamp [s]
    double gps_speed_noise = 0.12, gps_height_error = 2.5;
    bool   gps_height = true, barometer = false;
    double door = 0.4;                        ///< Pressure steps after 40 s and, back and further, after 75 s [hPa]
    double start_speed = 0, start_height = 400;
    unsigned seed = 1;
};

/// Truth at one moment.
struct Truth {
    double t = 0, speed = 0, accel = 0, yaw_rate = 0, slope = 0, body = 0;   ///< body = nose down [rad]
    double height = 0, heading = 0, north = 0, east = 0;
};

class Drive {
public:
    using Curve = std::function<double(double)>;
    /// Wanted acceleration and yaw rate over time, gradient over the distance.
    Curve accel = [](double) { return 0.0; }, turn = [](double) { return 0.0; }, slope = [](double) { return 0.0; };
    /// Additional vertical blow (kerbs) over time [m/s²]
    Curve blow = [](double) { return 0.0; };
    std::function<bool(double)> gps_on = [](double) { return true; }, imu_on = [](double) { return true; };

    explicit Drive(const Setup& setup) : s(setup), rng_(setup.seed) { now.speed = s.start_speed; now.height = s.start_height; }

    /// Drives on until `end`, feeds the filter and calls `look` 20 times per second.
    template <class Look> void run(miles::MotionFilter& f, double end, Look&& look) {
        const double dt = 1 / s.rate;
        for (; now.t < end; now.t += dt) {
            step(dt);
            if (imu_on(now.t)) imu(f, dt); else before_known_ = false;
            if (now.t >= next_gps_) { next_gps_ += 1; measureGps(); }
            if (waiting_ && now.t >= fix_.t + s.gps_late) { waiting_ = false; f.pushGps(fix_); }
            if (s.barometer && now.t >= next_press_) { next_press_ += 0.1; press(f); }
            if (now.t >= next_look_) { next_look_ += 0.05; look(now, f.at(now.t)); }
        }
    }

    Setup s;
    Truth now;

private:
    double noise(double sigma) { return sigma * std::normal_distribution<double>()(rng_); }

    void step(double dt) {
        const double before = now.speed, tilt = std::atan(now.slope);
        double a = accel(now.t);
        if (now.speed + a * dt < 0) a = -now.speed / dt;                 // Brakes do not push backwards
        now.speed += a * dt;
        now.accel = a;
        now.yaw_rate = now.speed > 0.1 ? turn(now.t) : 0;
        const double way = 0.5 * (before + now.speed) * dt;
        distance_ += way;
        now.slope = slope(distance_);
        now.height += way * std::sin(tilt);
        now.heading += now.yaw_rate * dt;
        now.north += way * std::cos(now.heading);
        now.east += way * std::sin(now.heading);
        // The body is a damped spring that leans by 5 mrad per m/s².
        const double w = 9, z = 0.35;
        body_rate_ += (w * w * (-0.005 * a - now.body) - 2 * z * w * body_rate_) * dt;
        now.body += body_rate_ * dt;
        tilt_rate_ = (std::atan(now.slope) - tilt) / dt;
    }

    struct Axis { double x, y, z; double dot(const Axis& o) const { return x * o.x + y * o.y + z * o.z; } };
    /// Axes of the camera as seen from the car.
    std::array<Axis, 3> mount() const {
        const double cy = std::cos(s.yaw), sy = std::sin(s.yaw), cp = std::cos(s.pitch), sp = std::sin(s.pitch),
                     cr = std::cos(s.roll), sr = std::sin(s.roll);
        const Axis x = {cp * cy, cp * sy, sp}, y = {-sy, cy, 0}, z = {-sp * cy, -sp * sy, cp};
        return {x, Axis{cr * y.x + sr * z.x, cr * y.y + sr * z.y, sr * z.z}, Axis{cr * z.x - sr * y.x, cr * z.y - sr * y.y, cr * z.z}};
    }
    static miles::Vec3 seen(const std::array<Axis, 3>& m, const Axis& v) {
        return {static_cast<float>(m[0].dot(v)), static_cast<float>(m[1].dot(v)), static_cast<float>(m[2].dot(v))};
    }

    void imu(miles::MotionFilter& f, double dt) {
        const double tilt = std::atan(now.slope), nose = -now.body;
        const double fx = now.accel + kG * std::sin(tilt), fy = now.speed * now.yaw_rate,
                     fz = -kG * std::cos(tilt) - now.speed * tilt_rate_ + blow(now.t);
        const double shake = s.vibration * std::min(1.0, now.speed / 30) + (now.speed > 0 ? 0.05 : 0.02);
        const std::array<Axis, 3> m = mount();
        const miles::Vec3 a = seen(m, {fx * std::cos(nose) - fz * std::sin(nose) + noise(0.5 * shake), fy + noise(0.5 * shake),
                                       fz * std::cos(nose) + fx * std::sin(nose) + noise(shake)});
        miles::Vec3 g = seen(m, {-now.yaw_rate * std::sin(tilt + nose) + noise(0.01 * shake),
                                 tilt_rate_ - body_rate_ + noise(0.01 * shake), now.yaw_rate * std::cos(tilt + nose)});
        if (before_known_) {                             // Somebody turns the phone
            auto change = [&](size_t i, size_t j) { return static_cast<float>((m[i].dot(m[j]) - before_[i].dot(m[j])) / dt); };
            g.x += change(1, 2);
            g.y += change(2, 0);
            g.z += change(0, 1);
        }
        before_ = m;
        before_known_ = true;
        auto clip = [&](double v) { return static_cast<float>(std::clamp(v, -s.range, s.range)); };
        f.pushImu(now.t,
                  {clip(a.x + s.accel_bias.x + noise(s.accel_noise)), clip(a.y + s.accel_bias.y + noise(s.accel_noise)),
                   clip(a.z + s.accel_bias.z + noise(s.accel_noise))},
                  {static_cast<float>(g.x + s.gyro_bias.x + noise(s.gyro_noise)), static_cast<float>(g.y + s.gyro_bias.y + noise(s.gyro_noise)),
                   static_cast<float>(g.z + s.gyro_bias.z + noise(s.gyro_noise))});
    }

    void measureGps() {
        height_error_ += -height_error_ / 40 + noise(s.gps_height_error * std::sqrt(2.0 / 40));
        if (!gps_on(now.t)) return;
        fix_ = {};
        fix_.t = now.t + s.gps_lag;
        fix_.lat = 50 + (now.north + noise(1.5)) / 111320;
        fix_.lon = 8 + (now.east + noise(1.5)) / (111320 * std::cos(rad(50)));
        fix_.accuracy = 4;
        fix_.has_speed = true;
        fix_.speed = static_cast<float>(std::max(0.0, now.speed + noise(s.gps_speed_noise)));
        fix_.speed_accuracy = 0.4f;
        fix_.has_heading = now.speed > 1.5;
        fix_.heading = static_cast<float>(std::remainder(now.heading + noise(0.2 / std::max(1.0, now.speed)), 2 * kPi) + kPi);
        fix_.heading = static_cast<float>(std::fmod(fix_.heading + kPi, 2 * kPi));
        fix_.has_altitude = s.gps_height;
        fix_.altitude = static_cast<float>(now.height + 47 + height_error_ + noise(0.3));   // Above the ellipsoid
        waiting_ = true;
    }

    void press(miles::MotionFilter& f) {
        weather_ += noise(0.003);
        cabin_ += -0.1 / 2 * cabin_ + noise(0.05 * std::sqrt(0.2 / 2));
        const double door = (now.t > 40 ? s.door : 0) - (now.t > 75 ? 1.5 * s.door : 0), wind = -0.02 * 0.6 * now.speed * now.speed / 100;
        const double p = 1013.25 * std::pow(1 - now.height / 44330.77, 5.255877);
        f.pushPressure(now.t, static_cast<float>(p + weather_ + cabin_ + door + wind + noise(0.11)));
    }

    std::mt19937 rng_;
    miles::GpsFix fix_;
    bool   waiting_ = false;
    std::array<Axis, 3> before_{};
    bool   before_known_ = false;
    double next_gps_ = 0.3, next_press_ = 0, next_look_ = 0;
    double distance_ = 0, body_rate_ = 0, tilt_rate_ = 0, height_error_ = 1, weather_ = 0, cabin_ = 0;
};

/// Collects values and answers with percentiles.
class Spread {
public:
    void   add(double v) { v_.push_back(std::fabs(v)); }
    size_t size() const { return v_.size(); }
    double at(double percent) {
        if (v_.empty()) return NAN;
        std::sort(v_.begin(), v_.end());
        return v_[std::min(v_.size() - 1, static_cast<size_t>(percent / 100 * static_cast<double>(v_.size())))];
    }
private:
    std::vector<double> v_;
};

} // namespace sim

#endif
