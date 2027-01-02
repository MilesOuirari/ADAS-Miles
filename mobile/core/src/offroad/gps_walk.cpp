#include "offroad/gps_walk.hpp"

namespace miles::offroad {
namespace {

constexpr double kSlip = 0.3;                       ///< What speed and direction do not tell [m per root of a second]
constexpr double kPush = 1.0;                       ///< How the speed changes between fixes [m/s per root of a second]
constexpr double kDrift = 0.3 * kDegree;            ///< Of the gyroscope [rad per root of a second]
constexpr double kNoGyro = 25 * kDegree;            ///< Without one a car may have turned by this [rad per root of a second]
constexpr double kRolls = 1.2;                      ///< Below a walk the course of GPS is noise [m/s]
constexpr double kOdd = 5, kOddMetres = 15;         ///< A fix farther off than both is left out
constexpr double kBelieve = 10;                     ///< ... for this long, then it is right and we are wrong [s]
constexpr double kGone = 10;                        ///< After so long without a fix the next one is taken as it is [s]
constexpr double kBackward = 110 * kDegree, kForward = 70 * kDegree;
constexpr double kMostBackTime = 20, kMostBackSpeed = 4;        ///< Nobody drives backwards for longer or faster [s], [m/s]
constexpr double kSlow = 0.7;                       ///< Below it the car may have changed between forwards and backwards [m/s]
constexpr double kOffCourse = 1.2;                  ///< Course and nose do not fit [rad]
constexpr int    kOddCourses = 3;                   ///< ... so many times in a row: the nose was wrong
constexpr double kHole = 0.5, kLongHole = 5;        ///< Nothing from the gyroscope: a turn may be missing; nobody knows the direction any more [s]
constexpr double kMostSigma = 60;                   ///< Then the place means nothing [m]
constexpr double kGoesOn = 0.5;                     ///< at() looks ahead at most this far [s]

} // namespace

void GpsWalk::predict(Time t, double turned) {
    const double dt = std::clamp(t - t_, 0.0, 5.0);
    const bool   old = t - t_ > 5;
    t_ = t;
    if (dt <= 0) { gyro_ += turned; return; }
    const double h = heading() + 0.5 * turned, c = std::cos(h), s = std::sin(h), v = x_[V];
    gyro_ += turned;
    x_[N] += v * c * dt;
    x_[E] += v * s * dt;
    double f[4][4] = {{1, 0, -v * s * dt, c * dt}, {0, 1, v * c * dt, s * dt}, {0, 0, 1, 0}, {0, 0, 0, 1}}, m[4][4] = {};
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) for (int k = 0; k < 4; ++k) m[i][j] += f[i][k] * var_[k][j];
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        double a = 0;
        for (int k = 0; k < 4; ++k) a += m[i][k] * f[j][k];
        var_[i][j] = a;
    }
    const double slip = standing_ ? 0.02 : kSlip;
    var_[N][N] += sq(slip) * dt;
    var_[E][E] += sq(slip) * dt;
    var_[C][C] = std::min(sq(kPi), var_[C][C] + sq(turned_known_ ? kDrift : standing_ ? 0.0 : kNoGyro) * dt);
    var_[V][V] = std::min(100.0, var_[V][V] + (standing_ ? 0.0 : sq(kPush)) * dt);
    if (old) { var_[N][N] += 1e4; var_[E][E] += 1e4; var_[V][V] = 25; x_[V] = 0; }
    if (standing_) measure({0, 0, 0, 1}, -x_[V], 0.05);
}

void GpsWalk::measure(const double (&row)[4], double off, double sigma) {
    double pr[4] = {}, s = sq(sigma);
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) pr[i] += var_[i][j] * row[j];
    for (int i = 0; i < 4; ++i) s += row[i] * pr[i];
    for (int i = 0; i < 4; ++i) x_[i] += pr[i] / s * off;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) var_[i][j] -= pr[i] * pr[j] / s;
    x_[C] = wrap(x_[C]);
}

void GpsWalk::forgetHeading() {
    for (int i = 0; i < 4; ++i) var_[i][C] = var_[C][i] = 0;
    var_[C][C] = sq(kPi);
    turned_known_ = nose_ = false;
    one_way_ = 0;
}

void GpsWalk::turn(Time t, double heading, int64_t source, bool standing) {
    if (!std::isfinite(t) || !std::isfinite(heading)) return;
    const double hole = last_seen_ > -1e17 ? t - last_seen_ : 0;
    if (hole > kLongHole) forgetHeading();
    else if (hole > kHole) var_[C][C] = std::min(sq(kPi), var_[C][C] + sq(kNoGyro) * hole);
    last_seen_ = t;
    standing_ = standing;
    const bool same = source == source_ && turned_known_;
    const double turned = same ? wrap(heading - gyro_) : 0;
    if (!same) {                                    // another zero, the same direction
        x_[C] = wrap(x_[C] + gyro_ - heading);
        gyro_ = heading;
        source_ = source;
        turned_known_ = true;
    }
    if (!begun_) { gyro_ = heading; return; }
    if (t < t_ - 2) t_ = t;                         // the clock was set back
    predict(std::max(t, t_), turned);
    gyro_ = heading;
    past_[past_at_++ % past_.size()] = {t_, x_[N], x_[E]};
}

bool GpsWalk::fix(const GpsFix& f) {
    if (!usable(f) || (f.t <= last_fix_ && f.t > last_fix_ - 5)) return false;
    const double accuracy = accuracyOf(f), sigma = kOneAxis * accuracy;
    if (accuracy > 100) return false;
    if (!map_.set) map_.begin(f.lat, f.lon);
    double north, east;
    map_.to(f.lat, f.lon, north, east);
    if (turned_known_ && f.t - last_seen_ > 2) turned_known_ = false;       // the gyroscope is silent
    if (begun_ && !turned_known_ && f.t > t_) predict(f.t, 0);
    if (f.has_altitude && std::isfinite(f.altitude)) {
        const double part = has_altitude_ && f.t - altitude_t_ < 60 ? share(std::max(0.0, f.t - altitude_t_), 8) : 1;
        altitude_ += part * (static_cast<double>(f.altitude) - altitude_);
        altitude_t_ = f.t;
        has_altitude_ = true;
    }
    const bool has_speed = f.has_speed && std::isfinite(f.speed) && f.speed >= 0;
    const double speed = has_speed ? static_cast<double>(f.speed) : 0;
    const double speed_sigma = std::clamp(std::isfinite(f.speed_accuracy) && f.speed_accuracy > 0 ? 0.5 * static_cast<double>(f.speed_accuracy) : 0.3, 0.2, 5.0);
    if (!begun_ || f.t < t_ - 5) {
        const double c = x_[C], cc = begun_ ? var_[C][C] : sq(kPi);
        for (auto& r : var_) for (double& v : r) v = 0;
        x_[N] = north; x_[E] = east; x_[C] = c; x_[V] = speed;
        var_[N][N] = var_[E][E] = sq(sigma);
        var_[C][C] = cc;
        var_[V][V] = has_speed ? sq(speed_sigma) : 25;
        t_ = f.t;
        begun_ = true;
        odd_since_ = -1e18;
        back_ = false;
        going_ = 0;
    } else {
        // Where we were at the time of the fix. What is off there is off now.
        double was_n = x_[N], was_e = x_[E], best = 0.15;
        for (const Past& p : past_) if (std::fabs(p.t - f.t) < best) { best = std::fabs(p.t - f.t); was_n = p.north; was_e = p.east; }
        const double dn = north - was_n, de = east - was_e, off = std::hypot(dn, de);
        const bool gone = !standing_ && f.t - last_fix_ > kGone;
        if (!gone && off > kOddMetres && off > kOdd * std::sqrt(var_[N][N] + var_[E][E] + 2 * sq(sigma))) {
            if (odd_since_ < f.t - 60 || odd_since_ > f.t) odd_since_ = f.t;
            if (f.t - odd_since_ < kBelieve) return false;
        }
        if (gone || odd_since_ > -1e17) {
            x_[N] += dn; x_[E] += de;
            for (int i = 0; i < 2; ++i) for (int j = 0; j < 4; ++j) var_[i][j] = var_[j][i] = 0;
            var_[N][N] = var_[E][E] = sq(sigma);
        } else {
            // The error of GPS wanders slowly: a fix after the other is no new proof, so each counts less.
            const double before = x_[E];
            measure({1, 0, 0, 0}, dn, 2 * sigma);
            measure({0, 1, 0, 0}, de - (x_[E] - before), 2 * sigma);
        }
        odd_since_ = -1e18;
    }
    last_fix_ = f.t;
    if (has_speed && !(standing_ && speed < 1)) {
        if (speed < kSlow) { going_ = 0; one_way_ = 0; }
        if (f.has_heading && std::isfinite(f.heading) && speed > kRolls) learnCourse(f, speed, speed_sigma);
        else if (speed < 0.5) back_ = false;
        measure({0, 0, 0, 1}, (back_ ? -speed : speed) - x_[V], speed_sigma);
    } else going_ = 0;
    return true;
}

/// Where the nose points, from where the car goes.
void GpsWalk::learnCourse(const GpsFix& f, double speed, double speed_sigma) {
    const double course = static_cast<double>(f.heading), width = std::hypot(3 * kDegree, std::max(0.3, speed_sigma) / speed);
    double off = wrap(course - heading());
    bool sure = var_[C][C] < sq(35 * kDegree);
    const bool was = back_;
    one_way_ += std::clamp(f.t - course_t_, 0.0, 2.0);
    course_t_ = f.t;
    const double beside = std::fabs(back_ ? wrap(off + kPi) : off);
    odd_courses_ = sure && beside > kOffCourse && beside < kBackward ? odd_courses_ + 1 : 0;
    if (odd_courses_ >= kOddCourses) { sure = nose_ = false; odd_courses_ = 0; }

    const int told = speed > kMostBackSpeed ? 1 : felt_ ? felt_ : going_;
    if (!(sure && nose_) && told) {                 // the way the car goes and which end goes first: that is the nose
        back_ = told < 0;
        nose_ = true;
        sure = false;
    } else if (!sure) {                             // the first direction at all: take it, but it may be the tail
        back_ = false;
        if (turned_known_) nose_ = false;           // without a gyroscope it is the best there is
    } else {
        if (std::fabs(off) > kBackward) back_ = true;
        else if (std::fabs(off) < kForward) back_ = false;
        if (was != back_) one_way_ = 0;
        if ((one_way_ > kMostBackTime && felt_ >= 0) || (back_ && speed > kMostBackSpeed)) {
            if (back_) x_[C] = wrap(x_[C] + kPi);   // it was the other way round from the beginning
            back_ = false;
            nose_ = true;
        }
    }
    off = wrap(course - heading() + (back_ ? kPi : 0));
    if (was != back_) { x_[V] = -x_[V]; for (int i = 0; i < 3; ++i) var_[i][V] = var_[V][i] = 0; }
    if (!sure) {
        x_[C] = wrap(x_[C] + off);
        for (int i = 0; i < 4; ++i) var_[C][i] = var_[i][C] = 0;
        var_[C][C] = sq(width);
    } else if (std::fabs(off) < kOffCourse) measure({0, 0, 1, 0}, off, std::max(width, 0.25 * std::fabs(off)));
    going_ = nose_ ? (back_ ? -1 : 1) : 0;
}

GpsWalk::Place GpsWalk::at(Time t) const {
    Place p;
    if (!begun_ || !std::isfinite(t)) return p;
    const double ahead = std::clamp(t - t_, 0.0, kGoesOn), late = std::max(0.0, t - std::max(t_, last_fix_) - kFresh);
    p.heading = wrap(heading());
    p.speed = standing_ ? 0 : x_[V];
    p.north = x_[N] + std::cos(p.heading) * p.speed * ahead;
    p.east  = x_[E] + std::sin(p.heading) * p.speed * ahead;
    // Errors of GPS are the same for many fixes in a row, so no number of them is better than about one.
    p.sigma = std::sqrt(std::max(var_[N][N], var_[E][E])) + (standing_ ? 0 : 0.5 * late * late);
    p.heading_sigma = nose_ ? std::min(kPi, std::sqrt(var_[C][C])) : kPi;
    p.altitude = altitude_;
    p.has_altitude = has_altitude_ && t - altitude_t_ < 60;
    p.known = p.sigma < kMostSigma;
    return p;
}

} // namespace miles::offroad
