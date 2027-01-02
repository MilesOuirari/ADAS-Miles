#ifndef MILES_TESTS_OFFROAD_CAR_HPP
#define MILES_TESTS_OFFROAD_CAR_HPP

/// A made-up car on made-up ground: what its motion sensors and a phone GPS would show. Truth is exact, errors are those of a phone.

#include "miles/motion.hpp"
#include "miles/slam.hpp"
#include "offroad/vec.hpp"
#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

namespace car {

using miles::Time;
using miles::Vec3;
using miles::offroad::D3;
using miles::offroad::kDegree;
using miles::offroad::kGravity;
using miles::offroad::kPi;
using miles::offroad::sq;
using miles::offroad::wrap;

/// Values of a sample for percentiles.
struct Spread {
    std::vector<double> v;
    void   add(double x) { v.push_back(std::fabs(x)); }
    double at(double share) {
        if (v.empty()) return NAN;
        std::sort(v.begin(), v.end());
        return v[std::min(v.size() - 1, static_cast<size_t>(share * static_cast<double>(v.size())))];
    }
};

struct Turn {                                       ///< Body to level, columns are the axes of the body
    D3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    D3 toBody(const D3& v) const { return {x.dot(v), y.dot(v), z.dot(v)}; }
};
/// Heading clockwise, nose up, right side down.
inline Turn turnOf(double h, double nose, double side) {
    const double ch = std::cos(h), sh = std::sin(h), cn = std::cos(nose), sn = std::sin(nose), cs = std::cos(side), ss = std::sin(side);
    return {{ch * cn, sh * cn, -sn}, {ch * sn * ss - sh * cs, sh * sn * ss + ch * cs, cn * ss}, {ch * sn * cs + sh * ss, sh * sn * cs - ch * ss, cn * cs}};
}
inline std::array<double, 4> quaternion(double h, double nose, double side) {
    const double ch = std::cos(h / 2), sh = std::sin(h / 2), cn = std::cos(nose / 2), sn = std::sin(nose / 2), cs = std::cos(side / 2), ss = std::sin(side / 2);
    return {cs * cn * ch + ss * sn * sh, ss * cn * ch - cs * sn * sh, cs * sn * ch + ss * cn * sh, cs * cn * sh - ss * sn * ch};
}

struct Errors {
    D3     gyro_offset{0.004, -0.003, 0.006};       ///< [rad/s]
    double gyro = 0.003, accel = 0.05;              ///< Per sample at 200 per second [rad/s], [m/s²]
    double shaking = 1.0;                           ///< While driving [m/s²]
    double wander = 2.5, quick = 0.5;               ///< Of GPS per axis [m]
    double gps_speed = 0.2, accuracy = 5;
};

class Car {
public:
    double t = 100, north = 0, east = 0, heading = 0.4, speed = 0, yaw_rate = 0, side = 0, nose = 0, way = 0;
    double hills = 0;                               ///< How much the ground leans with the place [rad]
    double fixed_side = 0, fixed_nose = 0;          ///< Lean that is always there
    double phone_side = 0, phone_nose = 0, phone_yaw = 0;       ///< How the phone sits in the car
    Errors errors;
    bool   gps_on = true;
    static constexpr double kLat = 47.3, kLon = 11.2;
    static constexpr double kStep = 0.005;

    explicit Car(unsigned seed = 1) : rng_(seed) {
        wander_n_ = noise(1); wander_e_ = noise(1); wander_h_ = noise(1);
        map_.begin(kLat, kLon);
        turn_ = turn();
    }

    /// One step of 5 ms: wants this speed (negative = backwards) and this turning.
    void step(double want_speed, double want_yaw_rate) {
        const double old_v = speed;
        speed += std::clamp(want_speed - speed, -3.0 * kStep, 2.0 * kStep);
        const double most = std::fabs(speed) / 4.5;                     // turning circle of a car
        const double target = spins ? want_yaw_rate : std::clamp(want_yaw_rate, -most, most);
        yaw_rate += std::clamp(target - yaw_rate, -2.5 * kStep, 2.5 * kStep);
        heading = wrap(heading + yaw_rate * kStep);
        north += std::cos(heading) * speed * kStep;
        east  += std::sin(heading) * speed * kStep;
        way   += std::fabs(speed) * kStep;
        side = fixed_side + hills * std::sin(0.11 * north + 0.07 * east);
        nose = fixed_nose + hills * std::sin(0.08 * north - 0.1 * east + 1);
        t += kStep;
        const Turn now = turn();
        // Turning between two steps from the axes before and after.
        const D3 w = (turn_.x.cross(now.x) + turn_.y.cross(now.y) + turn_.z.cross(now.z)) * (0.5 / kStep);
        rate_ = now.toBody(w);
        const double gain = (speed - old_v) / kStep, h = heading;
        const D3 a{std::cos(h) * gain - std::sin(h) * yaw_rate * speed, std::sin(h) * gain + std::cos(h) * yaw_rate * speed, 0};
        force_ = now.toBody(a - D3(0, 0, kGravity));
        turn_ = now;
    }
    Vec3 force() {
        const double s = speed == 0 ? 0 : errors.shaking * std::min(1.0, std::fabs(speed) / 2);
        return shown(force_, errors.accel + s, {});
    }
    Vec3 rate() { return shown(rate_, errors.gyro * (speed == 0 ? 0.3 : 3), errors.gyro_offset); }

    /// Once per second.
    miles::GpsFix fix() {
        const double keep = std::exp(-1.0 / 60), fresh = std::sqrt(1 - keep * keep);
        wander_n_ = keep * wander_n_ + fresh * noise(1);
        wander_e_ = keep * wander_e_ + fresh * noise(1);
        wander_h_ = keep * wander_h_ + fresh * noise(1);
        miles::GpsFix f;
        f.t = t;
        map_.from(north + errors.wander * wander_n_ + noise(errors.quick), east + errors.wander * wander_e_ + noise(errors.quick), f.lat, f.lon);
        f.altitude = static_cast<float>(500 + 2 * errors.wander * wander_h_);
        // Speed and course come from the same noisy vector, as in a receiver.
        const double vn = std::cos(heading) * speed + noise(errors.gps_speed), ve = std::sin(heading) * speed + noise(errors.gps_speed);
        f.speed = static_cast<float>(std::hypot(vn, ve));
        f.heading = static_cast<float>(std::atan2(ve, vn));
        f.accuracy = static_cast<float>(errors.accuracy);
        f.speed_accuracy = 0.5f;
        f.has_speed = f.has_altitude = true;
        f.has_heading = f.speed > 0.5f;
        return f;
    }
    double noise(double sigma) { return sigma * normal_(rng_); }
    const miles::offroad::MapMetres& map() const { return map_; }
    bool spins = false;                             ///< Turns on the spot like a tracked vehicle

private:
    Turn turn() const { return turnOf(heading, nose, side); }
    /// From the axes of the car into those of the phone.
    Vec3 shown(const D3& car, double spread, const D3& offset) {
        const Turn phone = turnOf(phone_yaw, phone_nose, phone_side);   // the phone as seen from the car
        const D3 v = phone.toBody(car) + offset + D3(noise(spread), noise(spread), noise(spread));
        return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
    }
    std::mt19937 rng_;
    std::normal_distribution<double> normal_;
    miles::offroad::MapMetres map_;
    double wander_n_ = 0, wander_e_ = 0, wander_h_ = 0;
    Turn   turn_;
    D3     rate_, force_{0, 0, -kGravity};
};

} // namespace car

#endif
