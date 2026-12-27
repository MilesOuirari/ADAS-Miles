#include "motion_estimator.hpp"
#include <algorithm>
#include <cmath>

namespace miles::motion {
namespace {

constexpr double sq(double v) { return v * v; }

/// The phone sits about this far in front of the rear axle, so bends pull it forward too [m].
constexpr double kAheadOfAxle = 1.5;

/// Growth of the uncertainty per square root of a second.
constexpr std::array<double, STATES> kDrift = {
    0.10,    // SPEED: vibration that does not average out, scale of the accelerometer
    2.0e-3,  // NOSE
    1.0e-3,  // BANK
    5.0e-5,  // UP
    2.0e-4,  // SIDE
    5.0e-4,  // PULL: temperature
    4.0e-5, 4.0e-5, 4.0e-5,   // BIAS
    1.0e-3,  // COURSE
    0.03,    // HEIGHT
    0.5,     // BARO: ventilation, wind and speed move it by metres within seconds
    0.25,    // GPS_HEIGHT
    2.0e-3,  // LAG
};

constexpr double kGpsHeightSigma = 5, kGpsHeightTime = 120;   // Error of the GPS height wanders within this range

} // namespace

double V3::norm() const { return std::sqrt(dot(*this)); }

V3 cross(const V3& a, const V3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

void Estimator::start() {
    *this = Estimator();
    set(SPEED, 0, 40);
    set(BIAS_X, 0, 0.02);
    set(BIAS_Y, 0, 0.02);
    set(BIAS_Z, 0, 0.02);
    set(COURSE, 0, 2);
    set(HEIGHT, 0, 1000);
    set(BARO, 0, 100);                                     // Weather
    set(GPS_HEIGHT, 0, kGpsHeightSigma);
    set(LAG, 0.2, 0.15);
    newMount();
}

void Estimator::newMount() {
    // "Level" was read from an accelerometer that may have been braking (0.1 rad),
    // and the first road may have had a gradient (0.03). The sum of nose angle and
    // driving direction only depends on the gradient, hence the correlation.
    constexpr double braking = 0.1, gradient = 0.03;
    set(NOSE, 0, braking);
    set(BANK, 0, 0.06);
    set(UP, 0, std::hypot(braking, gradient));
    set(SIDE, 0, 0.12);
    set(PULL, 0, 0.2);
    for (State b : {BIAS_X, BIAS_Y, BIAS_Z}) widen(b, 0.01);   // Whatever moved the phone may have disturbed these too
    p_[NOSE][UP] = p_[UP][NOSE] = -sq(braking);
    refresh();
}

void Estimator::turnMount(double pitch, double yaw, double sigma_pitch, double sigma_yaw) {
    // Attitude and gyroscope were right all the time. The driving direction moved in
    // the frame of the phone, and the turn was taken for a turn of the car.
    x_[UP]     += pitch;
    x_[SIDE]   -= yaw;
    x_[COURSE] -= yaw;
    widen(UP, sigma_pitch);
    widen(SIDE, sigma_yaw);
    widen(COURSE, sigma_yaw);
    refresh();
}

void Estimator::refresh() {
    sn_ = std::sin(x_[NOSE]); cn_ = std::cos(x_[NOSE]);
    sb_ = std::sin(x_[BANK]); cb_ = std::cos(x_[BANK]);
    su_ = std::sin(x_[UP]);   cu_ = std::cos(x_[UP]);
    ss_ = std::sin(x_[SIDE]); cs_ = std::cos(x_[SIDE]);
}

V3 Estimator::upward() const { return {sn_, -sb_ * cn_, -cb_ * cn_}; }
V3 Estimator::forward() const { return {cu_ * cs_, ss_, -su_ * cs_}; }

V3 Estimator::sideward() const {
    const V3 r = cross(-1.0 * upward(), forward());
    return (1.0 / r.norm()) * r;
}

void Estimator::move(const V3& force, const V3& turn, double dt) {
    const V3 w = turn - V3{x_[BIAS_X], x_[BIAS_Y], x_[BIAS_Z]};
    const V3 up = upward(), ahead = forward();
    const double about = w.y * sb_ + w.z * cb_;            // About the axis that points down after pitching
    course_rate = about / cn_;
    climb_rate  = -cross(w, up).dot(ahead);
    accel = force.dot(ahead) - gravity * up.dot(ahead) - x_[PULL] + kAheadOfAxle * sq(course_rate);

    x_[HEIGHT] += (x_[SPEED] + 0.5 * accel * dt) * climb() * dt;
    x_[SPEED]  = std::clamp(x_[SPEED] + accel * dt, -20.0, 95.0);
    x_[COURSE] += course_rate * dt;
    x_[BANK]   += (w.x + sn_ * course_rate) * dt;
    x_[NOSE]   += (w.y * cb_ - w.z * sb_) * dt;
    refresh();
    force_ = force_ + dt * force;
    turn_ = turn_ + dt * w;
    summed_ += dt;
}

void Estimator::spread(double dt) {
    if (dt <= 0) return;
    const V3 f = summed_ > 0 ? (1 / summed_) * force_ : gravity * upward();
    const V3 w = summed_ > 0 ? (1 / summed_) * turn_ : V3{};
    force_ = turn_ = {};
    summed_ = 0;

    const V3 up = upward(), pull = f - gravity * up;       // Acceleration of the car
    const double tn = sn_ / cn_, s = climb(), v = x_[SPEED];
    const double s_nose = cn_ * cu_ * cs_ + sb_ * sn_ * ss_ - cb_ * sn_ * su_ * cs_;
    const double s_bank = -cb_ * cn_ * ss_ - sb_ * cn_ * su_ * cs_;
    const V3 to_up = {-su_ * cs_, 0, -cu_ * cs_}, to_side = {-cu_ * ss_, cs_, su_ * ss_};

    struct Link { int to, from; double rate; };
    const Link links[] = {
        {SPEED, NOSE, -gravity * s_nose}, {SPEED, BANK, -gravity * s_bank},
        {SPEED, UP, pull.dot(to_up)}, {SPEED, SIDE, pull.dot(to_side)}, {SPEED, PULL, -1},
        {NOSE, BANK, -w.y * sb_ - w.z * cb_}, {NOSE, BIAS_Y, -cb_}, {NOSE, BIAS_Z, sb_},
        {BANK, NOSE, (w.y * sb_ + w.z * cb_) / sq(cn_)},
        {BANK, BIAS_X, -1}, {BANK, BIAS_Y, -tn * sb_}, {BANK, BIAS_Z, -tn * cb_},
        {COURSE, BANK, (w.y * cb_ - w.z * sb_) / cn_}, {COURSE, BIAS_Y, -sb_ / cn_}, {COURSE, BIAS_Z, -cb_ / cn_},
        {HEIGHT, SPEED, s}, {HEIGHT, NOSE, v * s_nose}, {HEIGHT, BANK, v * s_bank},
        {HEIGHT, UP, v * up.dot(to_up)}, {HEIGHT, SIDE, v * up.dot(to_side)},
        {GPS_HEIGHT, GPS_HEIGHT, -1 / kGpsHeightTime},
    };
    // P = (1 + A dt) P (1 + A dt)', A has only the elements above.
    double old[STATES][STATES];
    std::copy(&p_[0][0], &p_[0][0] + STATES * STATES, &old[0][0]);
    for (const Link& l : links)
        for (int k = 0; k < STATES; ++k) p_[l.to][k] += l.rate * dt * old[l.from][k];
    std::copy(&p_[0][0], &p_[0][0] + STATES * STATES, &old[0][0]);
    for (const Link& l : links)
        for (int k = 0; k < STATES; ++k) p_[k][l.to] += l.rate * dt * old[k][l.from];
    for (int i = 0; i < STATES; ++i) p_[i][i] += sq(kDrift[static_cast<size_t>(i)]) * dt;
    x_[GPS_HEIGHT] *= 1 - std::min(1.0, dt / kGpsHeightTime);
}

void Estimator::coast(double dt) {
    widen(SPEED, std::min(40.0, 1.5 * dt));
    const double turned = std::min(0.1, 0.015 * std::sqrt(dt));
    widen(NOSE, turned);
    widen(BANK, turned);
    widen(COURSE, std::min(2.0, 0.2 * dt));
    // After some seconds the old speed says nothing about the way any more.
    const double way = std::min(dt, 10.0);
    x_[HEIGHT] += x_[SPEED] * climb() * way;
    widen(HEIGHT, 0.02 * std::fabs(x_[SPEED]) * dt);
    spread(way);
    accel = course_rate = climb_rate = 0;
}

void Estimator::set(State s, double value, double sigma) {
    for (int k = 0; k < STATES; ++k) p_[s][k] = p_[k][s] = 0;
    p_[s][s] = sq(sigma);
    x_[s] = value;
    refresh();
}

bool Estimator::healthy() const {
    for (int i = 0; i < STATES; ++i) if (!std::isfinite(x_[i]) || !(p_[i][i] < 1e9)) return false;
    for (State b : {BIAS_X, BIAS_Y, BIAS_Z}) if (std::fabs(x_[b]) > 0.15) return false;   // More than any phone has
    return std::fabs(x_[NOSE]) < 1 && std::fabs(x_[BANK]) < 1 && std::fabs(x_[UP]) < 1 && std::fabs(x_[SIDE]) < 1;
}

double Estimator::sigma(State s) const { return std::sqrt(p_[s][s]); }
void   Estimator::widen(State s, double sigma) { p_[s][s] += sq(sigma); }

double Estimator::sigmaOf(const Term* terms, int count) const {
    double var = 0;
    for (int i = 0; i < count; ++i) for (int j = 0; j < count; ++j)
        var += terms[i].factor * terms[j].factor * p_[terms[i].state][terms[j].state];
    return std::sqrt(std::max(0.0, var));
}

void Estimator::correct(const Term* terms, int count, double residual, double sigma) {
    double ph[STATES], s = sq(sigma);
    for (int k = 0; k < STATES; ++k) {
        ph[k] = 0;
        for (int i = 0; i < count; ++i) ph[k] += p_[k][terms[i].state] * terms[i].factor;
    }
    for (int i = 0; i < count; ++i) s += ph[terms[i].state] * terms[i].factor;
    for (int i = 0; i < STATES; ++i) {
        x_[i] += ph[i] / s * residual;
        for (int j = 0; j < STATES; ++j) p_[i][j] -= ph[i] * ph[j] / s;
    }
    for (int i = 0; i < STATES; ++i) p_[i][i] = std::max(p_[i][i], 1e-14);
    x_[LAG] = std::clamp(x_[LAG], 0.0, 0.8);
    refresh();
}

void Estimator::measureSideways(const V3& force, const V3& turn, double sigma) {
    // A car in a bend: horizontal force to the side = speed * change of course,
    // whatever the bank of the road. The rest is a wrong idea of what is level.
    const V3 w = turn - V3{x_[BIAS_X], x_[BIAS_Y], x_[BIAS_Z]};
    const double rate = (w.y * sb_ + w.z * cb_) / cn_, v = x_[SPEED];
    const V3 ahead = forward(), up = upward();
    const V3 level_ahead = ahead - ahead.dot(up) * up;
    const Term t[] = {{BANK, -force.y * sb_ - force.z * cb_}, {SIDE, -force.dot(level_ahead)}, {SPEED, -rate},
                      {BIAS_Z, v * cb_ / cn_}, {BIAS_Y, v * sb_ / cn_}};
    correct(t, v * rate - force.dot(sideward()), sigma);
}

void Estimator::measureStanding(const V3& force, const V3& turn) {
    // Neighbouring samples share their error (the car still leans, or already
    // pulls), so each one counts for much less than its noise suggests.
    constexpr double lean = 0.5;
    const V3 w = turn - V3{x_[BIAS_X], x_[BIAS_Y], x_[BIAS_Z]};
    correct({{BIAS_X, 1}}, w.x, 0.003);
    correct({{BIAS_Y, 1}}, w.y, 0.003);
    correct({{BIAS_Z, 1}}, w.z, 0.003);
    correct({{SPEED, 1}}, -x_[SPEED], 0.02);
    correct({{NOSE, gravity * cn_ * cu_ * cs_}, {BANK, -gravity * cb_ * cn_ * ss_}, {PULL, 1}},
            force.dot(forward()) - gravity * climb() - x_[PULL], lean);
    correct({{BANK, gravity}}, -force.dot(sideward()), lean);
}

void Estimator::assumeSlope(double slope, double sigma) {
    correct({{NOSE, cn_ * cu_ * cs_}, {UP, cb_ * cn_ * cu_ * cs_}, {BANK, -cb_ * cn_ * ss_}}, slope - climb(), sigma);
}

double Estimator::climbSigma() const {
    const Term t[] = {{NOSE, cn_ * cu_ * cs_}, {UP, cb_ * cn_ * cu_ * cs_}, {BANK, -cb_ * cn_ * ss_}};
    return sigmaOf(t, 3);
}

} // namespace miles::motion
