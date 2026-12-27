#include "miles/motion.hpp"
#include "motion_parts.hpp"
#include <algorithm>
#include <cstdlib>

namespace miles {
using namespace motion;

namespace {

constexpr double kPi          = 3.14159265358979323846;
constexpr double kStep        = 0.04;   ///< Period of the uncertainty [s]
constexpr double kCheck       = 0.1;    ///< Period of the slow measurements [s]
constexpr double kGap         = 0.25;   ///< Longer pauses of the inertial sensors are not integrated over [s]
constexpr double kJump        = 1.0;    ///< Clock steps beyond this must be confirmed by a second sample [s]
constexpr double kLevelTime   = 0.5;    ///< Average that defines "level" at the start [s]
constexpr double kLongPause   = 20;     ///< After this the phone may sit differently [s]
constexpr double kUnknown     = 6;      ///< Speed with a larger sigma counts as unknown [m/s]
constexpr double kPressStep   = 0.2;    ///< Barometer samples are averaged over this time [s]

constexpr double sq(double v) { return v * v; }
bool finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
V3   wide(const Vec3& v) { return {v.x, v.y, v.z}; }
double wrap(double a) { return std::remainder(a, 2 * kPi); }

} // namespace

struct MotionFilter::Impl {
    Estimator  est;
    Level      level;
    Standstill still;
    BodyPitch  body;
    History    past;
    Position   place;

    bool running  = false;              ///< The estimator has a start
    bool levelled = false;              ///< Inertial samples can be used
    Time now      = 0;                  ///< The state belongs to this moment
    Time odd      = -1;                 ///< Time stamp that did not fit, waiting for a second one
    bool imu_seen = false;              ///< Since the last GPS fix

    // Collecting the first samples to find out what is level
    V3     sum;
    int    summed = 0;
    Time   sum_from = 0, last_sample = -1;

    // Inertial chain
    V3     base, force_before, turn_before;
    double since_spread = 0, since_check = 0, since_slope = 0;
    V3     mean_force, mean_turn;       ///< Sums since the last check
    double accel = 0, lateral = 0, yaw_rate = 0, slope = 0;   ///< Smoothed for display
    double bank = 0, bank_time = 0;     ///< Average while driving
    double tilted = 0;                  ///< Time with an impossible attitude [s]
    double pitched = 0;                 ///< Nose angle gained within about a second [rad]
    bool   slope_ok = false;

    // GPS
    GpsFix fix;                         ///< Last accepted
    bool   have_fix = false, course_known = false, height_known = false;
    int    outliers = 0;                ///< In a row, negative if GPS was slower than the filter
    double gps_noise = 0;               ///< Raised for some seconds after a wrong fix [m/s]

    // Barometer
    double press_sum = 0, press_time = 0, press_before = 0, press_noise = 1;
    int    press_count = 0, press_outliers = 0;
    Time   press_from = -1;
    bool   press_known = false;

    void begin(Time t) {
        est.start();
        running = true;
        now = t;
    }

    void imu(Time t, const Vec3& a, const Vec3& g);
    bool collect(Time t, const V3& a, const V3& g);
    void integrate(V3 force, const V3& turn, double dt);
    void check(double dt);
    void coast(Time t);
    void restart(Time t);
    void record();

    /// Runs `apply`, which corrects the estimator, and brings the history in line.
    template <class Apply> void correct(Apply&& apply) {
        const double speed = est[SPEED], course = est[COURSE], height = est[HEIGHT];
        apply();
        past.shift(est[SPEED] - speed, est[COURSE] - course, est[HEIGHT] - height);
    }

    void gps(const GpsFix& f);
    void gpsSpeed(const GpsFix& f);
    void gpsCourse(const GpsFix& f);
    void gpsHeight(const GpsFix& f);
    void pressure(Time t, float hpa);
    bool gpsFresh(double age) const { return have_fix && now - fix.t < age; }
};

// ---------------------------------------------------------------- inertial

void MotionFilter::Impl::imu(Time t, const Vec3& a, const Vec3& g) {
    if (!std::isfinite(t) || !finite(a) || !finite(g)) return;
    const V3 force = wide(a), turn = wide(g);
    if (force.norm() > 300 || turn.norm() > 60) return;    // Beyond every phone sensor

    const Time before = levelled ? now : last_sample;
    if (levelled || summed > 0) {
        const double dt = t - before;
        if (dt < -kJump || dt > kJump) {
            const bool confirmed = odd >= 0 && t > odd && t - odd < kGap;
            odd = t;
            if (!confirmed) return;
            restart(t);
        } else if (dt <= 0) {
            return;                                        // Late or twice: its neighbours were enough
        }
    }
    odd = -1;
    imu_seen = true;
    if (!levelled) {
        if (collect(t, force, turn)) { force_before = level.toLevel(force); turn_before = level.toLevel(turn); }
        return;
    }
    const double dt = t - now;
    if (dt > kGap) coast(t);
    // Blows from kerbs and potholes run into the range limit of the sensor on one
    // side first. Cutting both sides at the same height keeps their average right.
    base = base + share(dt, 0.5) * (force - base);
    constexpr double limit = 8;
    const V3 d = force - base;
    const V3 cut = base + V3{std::clamp(d.x, -limit, limit), std::clamp(d.y, -limit, limit), std::clamp(d.z, -limit, limit)};
    const double lost = (force - cut).norm();
    if (lost > 0) est.widen(SPEED, 0.5 * lost * std::min(dt, kGap));

    const V3 f = level.toLevel(cut), w = level.toLevel(turn);
    if (dt <= kGap) integrate(0.5 * (f + force_before), 0.5 * (w + turn_before), dt);
    force_before = f;
    turn_before = w;
    now = t;
    if (est.healthy()) {
        record();
    } else {
        begin(t);
        past.clear();
        levelled = course_known = height_known = press_known = false;
        summed = 0;
    }
}

bool MotionFilter::Impl::collect(Time t, const V3& a, const V3& g) {
    if (g.norm() > 0.25) { summed = 0; return false; }     // Still in somebody's hand, or in a tight bend
    if (summed == 0) { sum = {}; sum_from = t; }
    sum = sum + a;
    ++summed;
    last_sample = t;
    if (t - sum_from < kLevelTime || summed < 5) return false;
    const V3 mean = (1.0 / summed) * sum;
    summed = 0;
    if (mean.norm() < 5 || mean.norm() > 15) return false; // Falling or being thrown about
    level.set(mean);
    base = mean;
    if (!running) {
        begin(t);
    } else {
        coast(t);
        est.newMount();
    }
    est.gravity = std::clamp(mean.norm(), 9.6, 10.05);
    levelled = true;
    now = t;
    still.reset();
    body.reset();
    bank = bank_time = tilted = pitched = 0;
    slope_ok = false;
    if (have_fix && !past.empty()) return true;
    if (have_fix && now - fix.t < 1.5) {                   // It came while we were levelling
        const GpsFix early = fix;
        have_fix = false;
        record();
        gps(early);
    }
    return true;
}

void MotionFilter::Impl::integrate(V3 force, const V3& turn, double dt) {
    still.sample(force, turn, force.dot(est.forward()), dt);
    if (still.disturbed()) { levelled = false; summed = 0; return; }
    if (still.standing()) {
        est.accel = est.course_rate = est.climb_rate = 0;
    } else {
        est.move(force, turn, dt);
        place.move(course_known ? est[SPEED] : 0, est[COURSE], dt);
    }
    body.sample(est.climb_rate, est.accel, dt);

    // Neither a road nor a hard braking lifts the nose this fast this far. It is
    // the phone that was turned, so the driving direction has to be found again.
    constexpr double jerk = 0.07;
    pitched += est.climb_rate * dt - share(dt, 1) * pitched;
    if (std::fabs(pitched) > jerk) { est.widen(UP, std::fabs(pitched)); pitched = 0; }

    const double sideways = est.sigma(SPEED) < 3 ? est[SPEED] * est.course_rate : force.dot(est.sideward());
    accel    += share(dt, 0.2) * (est.accel - accel);
    lateral  += share(dt, 0.2) * (sideways - lateral);
    yaw_rate += share(dt, 0.08) * (est.course_rate - yaw_rate);
    slope    += share(dt, 0.7) * (est.climb() + body.angle() - slope);

    mean_force = mean_force + dt * force;
    mean_turn  = mean_turn + dt * turn;
    since_spread += dt;
    since_check  += dt;
    if (since_spread >= kStep) { est.spread(since_spread); since_spread = 0; }
    if (since_check >= kCheck) { check(since_check); since_check = 0; }
}

void MotionFilter::Impl::check(double dt) {
    const V3 force = (1 / dt) * mean_force, turn = (1 / dt) * mean_turn;
    mean_force = mean_turn = {};

    const bool was = still.standing();
    const bool gps_speed = gpsFresh(1.5) && fix.has_speed;
    const double since = gps_speed ? est[SPEED] - past.at(fix.t - est[LAG]).speed : 0;
    const bool stands = still.decide({est[SPEED], est.sigma(SPEED), accel, std::max(0.0, fix.speed + since), gps_speed}, dt);
    if (stands) {
        if (!was && std::fabs(accel) > 0.6) {              // That was never acceleration: attitude and offsets are wrong
            est.set(BIAS_X, turn.x, 0.003);
            est.set(BIAS_Y, turn.y, 0.003);
            est.set(BIAS_Z, turn.z, 0.003);
            levelled = false;
            summed = 0;
        }
        if (still.quiet()) est.measureStanding(force, turn);
        est.set(SPEED, 0, 0.05);
        accel = lateral = yaw_rate = 0;
        est.gravity += share(dt, 3) * (std::clamp(force.norm(), 9.5, 10.15) - est.gravity);
        return;
    }
    if (was) {
        const bool pushed = std::fabs(still.startSpeed()) > 0.1;
        est.set(SPEED, pushed ? still.startSpeed() : fix.speed, pushed ? 0.15 : 0.5);
    }
    correct([&] { est.measureSideways(force, turn, 0.4 + 0.1 * std::fabs(est[SPEED] * est.course_rate)); });
    est.gravity += share(dt, 60) * (std::clamp(force.dot(est.upward()), 9.5, 10.15) - est.gravity);

    // Roads are nearly level on average. This weak knowledge keeps the attitude
    // bounded in long tunnels and gives a gradient when there is no height at all.
    since_slope += dt;
    if (since_slope >= 1) { correct([&] { est.assumeSlope(0, 0.2); }); since_slope = 0; }

    slope_ok = est.sigma(SPEED) < 3 && est.climbSigma() < (slope_ok ? 0.016 : 0.012);

    if (std::fabs(est[SPEED]) > 3) {
        bank_time += dt;
        bank += std::max(dt / bank_time, share(dt, 60)) * (est[BANK] - bank);
    }
    // No road is that steep: somebody has turned the phone.
    const bool impossible = std::fabs(slope) > 0.35 || std::fabs(est[BANK] - bank) > 0.25;
    tilted = impossible ? tilted + dt : 0;
    if (tilted > 1) { levelled = false; summed = 0; }
}

/// Bridges a time without inertial samples.
void MotionFilter::Impl::coast(Time t) {
    const double dt = t - now;
    if (dt <= 0) return;
    est.spread(since_spread);
    est.coast(dt);
    place.move(course_known ? est[SPEED] : 0, est[COURSE], std::min(dt, 10.0));
    since_spread = since_check = 0;
    mean_force = mean_turn = {};
    still.reset();
    body.reset();
    accel = lateral = yaw_rate = 0;
    now = t;
}

/// The clock stepped or the app slept.
void MotionFilter::Impl::restart(Time t) {
    if (!levelled) { summed = 0; return; }
    const double pause = std::fabs(t - now);
    if (t < now) {
        past.clear();
        have_fix = false;
        now = t - kJump;
    }
    coast(t);
    est.widen(SPEED, std::min(40.0, 2 * pause));
    if (pause > kLongPause) { levelled = false; summed = 0; }
}

void MotionFilter::Impl::record() {
    if (!past.empty() && now - past.last().t < 0.0075) return;
    Moment m;
    m.t = now;
    m.speed = est[SPEED];
    m.speed_var = sq(est.sigma(SPEED));
    m.accel = accel;
    m.lateral = lateral;
    m.yaw_rate = yaw_rate;
    m.pitch = body.angle();
    m.slope = slope;
    m.course = est[COURSE];
    m.height = est[HEIGHT];
    m.lat = place.lat;
    m.lon = place.lon;
    m.standing = still.standing();
    past.add(m);
}

// ---------------------------------------------------------------- GPS

void MotionFilter::Impl::gps(const GpsFix& f) {
    if (!std::isfinite(f.t) || !std::isfinite(f.lat) || !std::isfinite(f.lon) || std::fabs(f.lat) > 90 || std::fabs(f.lon) > 180) return;
    if (have_fix && f.t <= fix.t && f.t > fix.t - 600) return;
    if (!levelled && summed > 0 && f.t - last_sample < 1) { fix = f; have_fix = true; return; }   // Used when level is known
    if (running && now - f.t > 3) return;
    if (!running) {
        begin(f.t);
    } else if (f.t - now > 0.5) {
        // Inertial samples stopped, or the time stamp is wrong. Two in a row decide.
        const bool silent = !imu_seen;
        imu_seen = false;
        if (!silent && levelled) return;
        coast(f.t);
    }
    imu_seen = false;
    if (past.empty()) record();
    correct([&] { gpsSpeed(f); });
    correct([&] { gpsCourse(f); });
    correct([&] { gpsHeight(f); });
    const double accuracy = std::isfinite(f.accuracy) && f.accuracy > 0 ? std::max(1.0f, f.accuracy) : 20;
    place.fix(f.lat, f.lon, accuracy, course_known ? est[SPEED] : 0, est[COURSE], std::clamp(now - f.t + est[LAG], 0.0, 3.0));
    fix = f;
    have_fix = true;
    record();
}

void MotionFilter::Impl::gpsSpeed(const GpsFix& f) {
    if (!f.has_speed || !std::isfinite(f.speed) || f.speed < 0 || f.speed > 100) return;
    if (std::isfinite(f.accuracy) && f.accuracy > 100) return;
    double sigma = std::isfinite(f.speed_accuracy) && f.speed_accuracy > 0 ? std::clamp(0.5 * f.speed_accuracy, 0.2, 10.0) : 0.5;
    if (est.sigma(SPEED) > 10) {
        est.set(SPEED, f.speed, std::hypot(sigma, 1.5 * std::max(0.0, now - f.t + est[LAG])));
        return;
    }
    if (still.standing()) return;                          // Noise; a real start is noticed by Standstill
    const Time   taken = f.t - est[LAG];
    const Moment then = past.at(taken);
    const double sign = then.speed < -0.5 ? -1 : 1;        // GPS does not tell reversing
    const double residual = f.speed - sign * then.speed;
    const Estimator::Term t[] = {{SPEED, sign}, {LAG, -sign * then.accel}};
    const double expected = std::hypot(est.sigmaOf(t, 2), sigma);
    // Reflections make fixes jump to and fro; then neighbours are not trusted
    // either. Three that miss in the same direction mean that the filter is wrong.
    gps_noise *= 0.7;
    if (std::fabs(residual) > 3 * expected) {
        outliers = residual > 0 ? std::max(1, outliers + 1) : std::min(-1, outliers - 1);
        gps_noise = std::max(gps_noise, 0.5 * std::fabs(residual));
    } else {
        outliers = 0;
    }
    const bool lost = std::abs(outliers) >= 3;
    if (lost) est.widen(SPEED, std::fabs(residual));
    else      sigma = std::max(sigma, gps_noise);
    est.correct(t, residual, sigma);
    if (lost) {                                            // Gravity taken for acceleration: the phone was moved
        outliers = 0;
        levelled = false;
        summed = 0;
    }
}

void MotionFilter::Impl::gpsCourse(const GpsFix& f) {
    if (!f.has_heading || !std::isfinite(f.heading) || std::fabs(f.heading) > 7) return;
    const double speed = std::fabs(est[SPEED]);
    if (speed < 3 || est[SPEED] < 0 || est.sigma(SPEED) > 3) return;
    const double sigma = 0.01 + 0.4 / speed;
    const Time   taken = f.t - est[LAG];
    const Moment then = past.at(taken);
    const double residual = wrap(f.heading - then.course);
    if (!course_known || std::fabs(residual) > 5 * std::hypot(sigma, est.sigma(COURSE))) {
        est.set(COURSE, est[COURSE] + residual, 2 * sigma);
        course_known = true;
    } else {
        est.correct({{COURSE, 1}, {LAG, -then.yaw_rate}}, residual, sigma);
    }
}

void MotionFilter::Impl::gpsHeight(const GpsFix& f) {
    if (!f.has_altitude || !std::isfinite(f.altitude) || std::fabs(f.altitude) > 9000) return;
    const double accuracy = std::isfinite(f.accuracy) && f.accuracy > 0 ? f.accuracy : 20;
    if (accuracy > 40) return;
    const double sigma = 0.7 * std::max(1.0, accuracy / 5);
    const Time   taken = f.t - est[LAG];
    const Estimator::Term t[] = {{HEIGHT, 1}, {GPS_HEIGHT, 1}};
    const double residual = f.altitude - past.at(taken).height - est[GPS_HEIGHT];
    if (height_known && std::fabs(residual) > 4 * std::hypot(est.sigmaOf(t, 2), sigma)) est.widen(GPS_HEIGHT, std::fabs(residual));
    est.correct(t, residual, sigma);
    height_known = true;
}

// ---------------------------------------------------------------- barometer

void MotionFilter::Impl::pressure(Time t, float hpa) {
    if (!levelled || !std::isfinite(t) || !(hpa > 300 && hpa < 1100) || std::fabs(t - now) > 1) return;
    if (press_count == 0 || t - press_from > 1 || t < press_from) { press_sum = press_time = 0; press_count = 0; press_from = t; }
    press_sum += 44330.77 * (1 - std::pow(hpa / 1013.25, 0.190263));
    press_time += t - press_from;
    ++press_count;
    if (t - press_from < kPressStep && press_count < 50) return;

    const double height = press_sum / press_count;
    const Time   middle = press_from + press_time / press_count;
    press_count = 0;
    const Estimator::Term terms[] = {{HEIGHT, 1}, {BARO, 1}};
    const double residual = height - past.at(middle).height - est[BARO];
    if (press_known) press_noise += 0.05 * (std::min(9.0, 0.5 * sq(height - press_before)) - press_noise);
    press_before = height;
    const double sigma = std::clamp(std::sqrt(press_noise), 0.2, 3.0);
    if (press_known && std::fabs(residual) > 4 * std::hypot(est.sigmaOf(terms, 2), sigma)) {
        // A door, a window or the entry of a tunnel. One value may be a blow of
        // wind; a second one means that the pressure inside has a new level.
        if (++press_outliers < 2) return;
        est.widen(BARO, std::fabs(residual));
    }
    press_outliers = 0;
    correct([&] { est.correct(terms, residual, sigma); });
    press_known = true;
}

// ---------------------------------------------------------------- interface

MotionFilter::MotionFilter() : impl_(new Impl) {}
MotionFilter::~MotionFilter() = default;
void MotionFilter::reset() { *impl_ = Impl(); }
void MotionFilter::pushImu(Time t, const Vec3& accel, const Vec3& gyro) { impl_->imu(t, accel, gyro); }
void MotionFilter::pushGps(const GpsFix& fix) { impl_->gps(fix); }
void MotionFilter::pushPressure(Time t, float hpa) { impl_->pressure(t, hpa); }

EgoMotion MotionFilter::at(Time t) const {
    const Impl& s = *impl_;
    EgoMotion e;
    e.t = t;
    if (!s.running || s.past.empty() || !std::isfinite(t)) return e;
    const Moment m = s.past.at(t);
    const double ahead = std::max(0.0, t - m.t), dt = std::min(ahead, 0.5);

    double speed = m.speed + m.accel * dt;
    if (speed * m.speed < 0) speed = 0;                    // Braking ends at standstill
    // Our model of the sensors is not perfect either: never claim less than 0.12 m/s.
    const double sigma = std::sqrt(m.speed_var + sq(0.12) + sq(1.5 * ahead));
    const bool   stands = s.still.standing() && ahead < 1;
    e.speed       = static_cast<float>(m.standing ? 0 : std::fabs(speed));
    e.speed_sigma = sigma < kUnknown ? static_cast<float>(stands ? 0.05 : sigma) : kInf;
    e.accel       = static_cast<float>(ahead > 1 ? 0 : m.accel);
    e.lateral     = static_cast<float>(m.lateral);
    e.yaw_rate    = static_cast<float>(m.yaw_rate);
    e.pitch_offset = static_cast<float>(m.pitch);
    e.slope       = static_cast<float>(std::clamp(m.slope, -0.4, 0.4));
    e.slope_valid = s.slope_ok && ahead < 2;
    e.gps_ok      = s.have_fix && t - s.fix.t < 2.5 && s.fix.accuracy < 50;
    if (s.place.known()) {
        e.lat = m.lat;
        e.lon = m.lon;
        e.gps_accuracy = static_cast<float>(s.place.sigma);
    }
    if (s.height_known || s.press_known) e.altitude = static_cast<float>(m.height);
    double course = std::fmod(m.course + m.yaw_rate * dt, 2 * kPi);
    if (course < 0) course += 2 * kPi;
    e.heading = static_cast<float>(course);
    return e;
}

bool MotionFilter::mountAngles(float& pitch, float& roll) const {
    const Impl& s = *impl_;
    if (!s.levelled || s.bank_time < 10 || s.est.sigma(UP) > 0.03) return false;
    // "Down" of an average road: level across, in line with the driving direction.
    const double up = s.est[UP];
    const V3 down = s.level.toCamera({std::sin(up), std::cos(up) * std::sin(s.bank), std::cos(up) * std::cos(s.bank)});
    pitch = static_cast<float>(std::asin(std::clamp(down.x, -1.0, 1.0)));
    roll  = static_cast<float>(std::atan2(down.y, down.z));
    return true;
}

} // namespace miles
