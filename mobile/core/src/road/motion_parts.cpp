#include "motion_parts.hpp"
#include <algorithm>

namespace miles::motion {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kMetresPerDegree = 111320;
constexpr double sq(double v) { return v * v; }
double cosLat(double lat) { return std::max(0.01, std::cos(lat * kPi / 180)); }
} // namespace

void Level::set(const V3& mean_force) {
    z_ = (-1 / mean_force.norm()) * mean_force;            // An accelerometer at rest shows "up"
    x_ = V3{1, 0, 0} - z_.x * z_;
    x_ = (1 / x_.norm()) * x_;
    y_ = cross(z_, x_);
}

void Standstill::sample(const V3& force, const V3& turn, double along, double dt) {
    if (!begun_) { f_mean_ = force; w_mean_ = turn; level_ = along; begun_ = true; }
    const double k = share(dt, 0.12);
    const V3 df = force - f_mean_, dw = turn - w_mean_;
    f_mean_ = f_mean_ + k * df;
    w_mean_ = w_mean_ + k * dw;
    f_var_ += k * (df.dot(df) - f_var_);
    w_var_ += k * (dw.dot(dw) - w_var_);
    turned_ = turned_ + dt * (turn - w_rest_) - share(dt, 1) * turned_;
    w_rest_ = w_rest_ + share(dt, 5) * (turn - w_rest_);
    stood_ += dt;
    if (!standing_ || stood_ < 1.0) {                      // The car still rocks right after stopping
        level_ += share(dt, 0.25) * (along - level_);
        return;
    }
    // Sum of the push beyond the level at rest. The small dead zone keeps sensor
    // noise and people moving in the car from adding up.
    const double push = along - level_, dead = 0.06;
    if (pushed_ != 0 ? pushed_ > 0 : push > 0) pushed_ = std::max(0.0, pushed_ + (push - dead) * dt);
    else                                       pushed_ = std::min(0.0, pushed_ + (push + dead) * dt);
    if (std::fabs(pushed_) < 0.04) level_ += share(dt, 1.5) * push;
}

bool Standstill::decide(const Hints& h, double dt) {
    const double shake = std::sqrt(f_var_), wobble = std::sqrt(w_var_);
    if (standing_) {
        if (std::fabs(pushed_) > 0.15 || (h.gps_fresh && h.gps_speed > 1.0)) {
            standing_ = false;
            calm_time_ = silent_time_ = left_ = 0;
            return false;
        }
        f_calm_ += share(dt, 5) * (std::clamp(shake, 0.02, 0.5) - f_calm_);
        w_calm_ += share(dt, 5) * (std::clamp(wobble, 0.0005, 0.01) - w_calm_);
        return true;
    }
    // With a well known speed a little vibration (diesel, music) does not matter.
    // After minutes without GPS only a very quiet car is believed to stand.
    const bool   sure = h.speed_sigma < 0.5, gps_zero = h.gps_fresh && h.gps_speed < 0.15;
    const double still_shake = std::max(0.12, f_calm_), still_wobble = std::max(0.0035, w_calm_);
    const bool   silent = shake < 1.4 * still_shake && wobble < 1.4 * still_wobble;
    const bool   calm = sure ? shake < 2 * still_shake && wobble < 4 * still_wobble : silent;   // The body still rocks after a hard stop
    const bool   gps_moves = h.gps_fresh && h.gps_speed > 0.8;
    const double speed = std::fabs(h.speed);
    const bool   slow = gps_zero ? speed < 0.8 : speed < 0.1 + (sure ? 1.0 : 3.0) * h.speed_sigma && !gps_moves;
    const bool   steady = std::fabs(h.accel) < (sure ? 0.25 : 0.6);
    left_ += dt;
    calm_time_ = calm && slow && steady ? calm_time_ + dt : 0;
    // No moving car is silent for long, whatever the estimated speed says.
    silent_time_ = silent && !gps_moves ? silent_time_ + dt : 0;
    // A car that has just begun to creep is as calm as a standing one.
    if (calm_time_ > (sure ? (left_ < 3 ? 1.0 : 0.15) : h.speed_sigma < 6 ? 2.0 : 4.0) || silent_time_ > 5) {
        standing_ = true;
        pushed_ = stood_ = 0;
        turned_ = {};
        w_rest_ = w_mean_;
    }
    return standing_;
}

namespace { constexpr double kLean = 0.005; }              // Nose rises by this much per m/s² [rad]

void BodyPitch::reset(double accel) {
    angle_ = std::clamp(-kLean * accel, -0.1, 0.1);
    trend_ = 0;
}

void BodyPitch::sample(double nose_up_rate, double accel, double dt) {
    constexpr double corner = 2.5, damping = 1.2;          // [rad/s]
    const double e = -kLean * accel - angle_;
    trend_ += corner * corner * e * dt;                    // Swallows gyro bias and long bends of the road
    angle_ += (-nose_up_rate + trend_ + 2 * damping * corner * e) * dt;
    angle_ = std::clamp(angle_, -0.1, 0.1);
    trend_ = std::clamp(trend_, -0.1, 0.1);
}

void History::add(const Moment& m) {
    ring_[head_] = m;
    head_ = (head_ + 1) % kSize;
    count_ = std::min(count_ + 1, kSize);
}

Moment History::at(Time t) const {
    if (t >= last().t) return last();
    if (t <= get(0).t) return get(0);
    size_t lo = 0, hi = count_ - 1;                        // get(lo).t < t <= get(hi).t
    while (hi - lo > 1) {
        const size_t mid = (lo + hi) / 2;
        (get(mid).t < t ? lo : hi) = mid;
    }
    const Moment &a = get(lo), &b = get(hi);
    const double k = (t - a.t) / std::max(1e-6, b.t - a.t);
    auto mix = [k](double p, double q) { return p + k * (q - p); };
    Moment m;
    m.t = t;
    m.speed = mix(a.speed, b.speed);       m.speed_var = mix(a.speed_var, b.speed_var);
    m.accel = mix(a.accel, b.accel);       m.lateral = mix(a.lateral, b.lateral);
    m.yaw_rate = mix(a.yaw_rate, b.yaw_rate);
    m.pitch = mix(a.pitch, b.pitch);       m.slope = mix(a.slope, b.slope);
    m.course = mix(a.course, b.course);    m.height = mix(a.height, b.height);
    m.lat = mix(a.lat, b.lat);             m.lon = mix(a.lon, b.lon);
    m.standing = a.standing && b.standing;
    return m;
}

void History::shift(double speed, double course, double height) {
    for (size_t i = 1; i <= count_; ++i) {
        Moment& m = ring_[(head_ + kSize - i) % kSize];
        if (!m.standing) m.speed += speed;                 // Zero was certain
        m.course += course;
        m.height += height;
    }
}

void Position::move(double speed, double course, double dt) {
    if (!known_) return;
    lat += speed * std::cos(course) * dt / kMetresPerDegree;
    lon += speed * std::sin(course) * dt / (kMetresPerDegree * cosLat(lat));
    sigma = std::sqrt(sq(sigma) + sq(0.7) * dt) + 0.01 * std::fabs(speed) * dt;
}

void Position::fix(double new_lat, double new_lon, double accuracy, double speed, double course, double age) {
    // The fix shows where the car was `age` seconds ago.
    new_lat += speed * std::cos(course) * age / kMetresPerDegree;
    new_lon += speed * std::sin(course) * age / (kMetresPerDegree * cosLat(new_lat));
    const double north = (new_lat - lat) * kMetresPerDegree, east = (new_lon - lon) * kMetresPerDegree * cosLat(lat);
    const double spread = std::hypot(sigma, accuracy);
    const bool   jump = std::hypot(north, east) > 4 * spread + 10;
    if (known_ && jump && ++refused_ < 3) return;          // One wild fix is ignored, three in a row are true
    if (!known_ || jump) {
        lat = new_lat;
        lon = new_lon;
        sigma = accuracy;
    } else {
        const double gain = std::max(0.2, sq(sigma) / sq(spread));
        lat += gain * north / kMetresPerDegree;
        lon += gain * east / (kMetresPerDegree * cosLat(lat));
        sigma *= std::sqrt(1 - gain);
        sigma = std::max(sigma, 0.7 * accuracy);           // Neighbouring fixes share their error
    }
    known_ = true;
    refused_ = 0;
}

} // namespace miles::motion
