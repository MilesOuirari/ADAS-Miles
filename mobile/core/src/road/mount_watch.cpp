#include "mount_watch.hpp"
#include "motion_parts.hpp"
#include <algorithm>
#include <cmath>

namespace miles::motion {
namespace {

constexpr double kDegree = 3.14159265358979323846 / 180;
constexpr int    kLong = 50, kShort = 20;                  // Entries that are averaged before and after the step
constexpr int    kGaps[] = {10, 30, 55};                   // Entries between them: the turn itself takes up to a second
constexpr int    kWindow = 2 * kLong + 55;
constexpr double kMaybe[] = {0.65, 0.65, 0.5};             // Smallest scores that are reported; the camera is slow to notice roll
constexpr double kTooFast[] = {5 * kDegree, 8 * kDegree, 8 * kDegree};   // Within half a second no car does this
constexpr double kGrip = 3.5;                              // Up to this push to the side tyres hardly drift [m/s²]
constexpr double kCreeping = 0.22;                         // Fastest turn of a car at less than 1 m/s [rad/s]
constexpr double kWander = 3;                              // Sigmas that noise may turn the angle
constexpr double kPatience = 15;                           // Time for putting the phone back [s]
constexpr double kFar = 45 * kDegree;                      // Beyond this nothing is left of the old position

enum { PITCH, YAW, ROLL };

struct Steps {
    double near, wide, straight;    ///< Size of the step: from the nearest values, from all, and without the slope
    double rest;                    ///< What the model does not explain, root of the mean square
    double going;                   ///< Change within one of the averages: a phone that slipped lies still again
};

/// `value(i)` is the angle i entries ago.
template <class Get> Steps steps(int gap, Get&& value) {
    double before = 0, after = 0, near_before = 0, near_after = 0, tilt_before = 0, tilt_after = 0, square = 0;
    for (int i = 0; i < kLong; ++i) {
        const double a = value(kLong + gap + i), b = value(kLong - 1 - i);        // Outwards from the gap
        before += a;
        after += b;
        square += a * a + b * b;
        tilt_before -= (i - 0.5 * (kLong - 1)) * a;
        tilt_after += (i - 0.5 * (kLong - 1)) * b;
        if (i < kShort) { near_before += a; near_after += b; }
    }
    before /= kLong;
    after /= kLong;
    constexpr double spread = kLong * (static_cast<double>(kLong) * kLong - 1) / 12;
    tilt_before /= spread;
    tilt_after /= spread;
    Steps s;
    s.near = (near_after - near_before) / kShort;
    s.wide = after - before;
    s.straight = s.wide - 0.5 * (tilt_before + tilt_after) * (kLong + gap);
    s.going = kLong * std::max(std::fabs(tilt_before), std::fabs(tilt_after));
    s.rest = std::sqrt(std::max(0.0, square / (2 * kLong) - 0.5 * (before * before + after * after)));
    return s;
}

/// The three angles are summed up one by one. Large turns about two axes at once also turn the phone about the third.
void mix(MountWatch::Turn& turn) {
    for (int k = 0; k < 3; ++k) turn.sigma[k] = std::hypot(turn.sigma[k], turn.angle[(k + 1) % 3] * turn.angle[(k + 2) % 3]);
}

} // namespace

void MountWatch::sample(Time t, double dt, const Input& in) {
    // Phone and rear axle do not move in the same direction in a bend, and the
    // body leans against the push. Both belong to the car, not to the holder.
    constexpr double ahead_of_axle = 1.5, drift_angle = 0.002, dive = 0.0023, lean = 0.005;
    const double rolls = in.standing ? 0 : std::clamp((in.speed - 3) / 3, 0.0, 1.0);
    const double inverse = rolls / std::max(in.speed, 3.0);
    const double turn[3] = {in.pitch_rate, in.yaw_rate, in.roll_rate};
    const double rate[3] = {in.pitch_rate + in.push_up * inverse, in.yaw_rate - in.push_right * inverse, in.roll_rate};
    // Slow sensors fold fast trembling into slow turns: the sum wanders off although nothing turned.
    const double folded = std::clamp((dt - 0.012) / 0.006, 0.0, 1.0);
    for (int k = 0; k < 3; ++k) {
        const double jump = rate[k] - 2 * rate_[k][0] + rate_[k][1];
        noise_[k] += share(dt, 1) * (folded * jump * jump / 6 * dt - noise_[k]);
        rate_[k][1] = rate_[k][0];
        rate_[k][0] = rate[k];
        drift_[k] += share(dt, 10) * (std::clamp(rate[k], -0.05, 0.05) - drift_[k]);
        angle_[k] += (rate[k] - drift_[k]) * dt;
        gyro_[k] += turn[k] * dt;
    }
    const double moving = in.standing ? 0 : 1;
    accel_ += share(dt, 0.1) * (moving * in.accel - accel_);
    right_ += share(dt, 0.1) * (moving * in.push_right - right_);
    bend_  += share(dt, 0.1) * (in.yaw_rate * inverse - bend_);

    Entry e;
    e.angle[PITCH] = angle_[PITCH] + dive * accel_;
    e.angle[YAW]   = angle_[YAW] + ahead_of_axle * bend_ - drift_angle * right_;
    e.angle[ROLL]  = angle_[ROLL] + lean * right_;
    std::copy(gyro_, gyro_ + 3, e.gyro);
    e.speed = in.speed;
    e.turning = std::fabs(in.yaw_rate);
    e.accel = moving * in.accel;
    e.pushed = std::fabs(right_);
    e.bend = in.standing ? 0 : in.yaw_rate / std::max(in.speed, 3.0);
    e.blows = blows_ += in.blow * dt;
    e.standing = in.standing;
    unsure_ = in.sure ? std::max(0.0, unsure_ - dt) : kWindow * kPeriod;
    quiet_ = std::max(0.0, quiet_ - dt);
    held_for_ += dt;

    // The angles change little within one sample, so slow sensors are filled up in between.
    for (double at = kPeriod - since_; at <= dt; at += kPeriod) {
        Entry m = e;
        for (int k = 0; k < 3; ++k) {
            m.angle[k] = last_.angle[k] + at / dt * (e.angle[k] - last_.angle[k]);
            m.gyro[k] = last_.gyro[k] + at / dt * (e.gyro[k] - last_.gyro[k]);
        }
        ring_[static_cast<size_t>(head_)] = m;
        head_ = (head_ + 1) % kSize;
        count_ = std::min(count_ + 1, kSize);
        ++ago_;
    }
    since_ = std::fmod(since_ + dt, kPeriod);
    last_ = e;
    now_ = t;
}

MountWatch::Turn MountWatch::compare(int gap) const {
    const int size = 2 * kLong + gap;
    double turning = 0, before = 0, after = 0, bent = 0, pushed = 0;
    int standing = 0;
    for (int i = 0; i < size; ++i) {
        const Entry& e = back(i);
        turning += e.turning / size;
        standing += e.standing;
        pushed = std::max(pushed, e.pushed);
        if (i < kLong) { after += e.accel / kLong; bent += e.bend / kLong; }
        if (i >= kLong + gap) { before += e.accel / kLong; bent -= e.bend / kLong; }
    }
    const double slowest = std::min({back(0).speed, back(size / 2).speed, back(size - 1).speed});
    const double v = std::max(unsure_ > 0 ? 1.0 : slowest, 0.7), pause = gap * kPeriod;
    // At walking speed the push is lost in the noise: every turn of the car, every kerb
    // and the ramp of a car park would count.
    const double slow = std::clamp((6 - v) / 3, 0.0, 1.0), crawling = slow * turning * (pause + kLong * kPeriod);
    const bool   stands = standing == size;
    // A kerb is no turn, but it may seem to be one if the sensor could not follow it.
    const double blow = 0.3 * (back(0).blows - back(size - 1).blows) / v;
    // How far in front of the rear axle the phone sits differs from car to car,
    // and up to a few m/s a ramp cannot be told from a phone that tips.
    const double ahead = 1.2 * std::fabs(bent), ramp = 10 * kDegree * slow;
    // Whoever swerves round an obstacle drifts: up to some degrees the car does not go where it points.
    const double drift = 0.7 * kDegree * std::max(0.0, pushed - kGrip);

    Turn out;
    out.t = now_ - 0.5 * size * kPeriod;
    double largest = 0;
    for (int k = 0; k < 3; ++k) {
        const Steps s = steps(gap, [&](int i) { return back(i).angle[k]; });
        // Largest step that was seen on real roads, more on rough ones. A standing
        // car only leans when somebody gets in.
        double most = s.rest + kWander * std::sqrt(noise_[k] * (pause + kLong * kPeriod));
        if (k == PITCH) most += stands ? 1.0 * kDegree : (0.35 + 5 / v + 0.25 * std::fabs(after - before)) * kDegree + ramp + blow;
        if (k == YAW)   most += stands ? 0.4 * kDegree : (0.35 + 3 / v + 5 * turning + 0.2 * pause) * kDegree + crawling + ahead + drift + blow;
        if (k == ROLL)  most += stands ? 1.8 * kDegree : (1 + slow) * (3.0 + 1 / v + 3 * turning + 1.5 * pause) * kDegree;
        // Blows and brakes shake the accelerometer, but only a turn shows in the gyroscope.
        const Steps  g = steps(gap, [&](int i) { return back(i).gyro[k]; });
        const double sign = s.wide < 0 ? -1 : 1, felt = 2.5 * std::max(sign * g.near, sign * g.straight);
        const double least = std::max(0.0, std::min({sign * s.near, sign * s.wide, sign * s.straight, felt}) - s.going);
        double score = least / most;
        // Creeping with the wheel turned looks like standing, but the car turns.
        if (k == YAW && stands && least < most + kCreeping * (pause + kShort * kPeriod)) score = std::min(score, 0.99);
        out.score = std::max(out.score, score);
        // At walking speed even large turns stay below the bar. Asking the camera costs little.
        out.odd |= score > (stands ? 1 : 1 - 0.4 * slow) * kMaybe[k];
        out.angle[k] = 0.5 * (s.near + s.straight);
        out.sigma[k] = most / (k == ROLL ? 5 : 4);
        largest = std::max(largest, std::fabs(out.angle[k]));
    }
    mix(out);
    if (out.score >= 1) out.kind = largest < kFar ? MountTurn::Kind::TURNED : MountTurn::Kind::LOST;
    return out;
}

/// Changes the memory as if the phone had always been where it is now. `ago`: entries since the turn was measured.
void MountWatch::forget(const Turn& turn, int gap, int ago) {
    const int begin = ago + kLong;
    double level[3] = {};
    for (int i = begin - kShort; i < begin; ++i) for (int k = 0; k < 3; ++k) level[k] += back(i).angle[k] / kShort;
    for (int i = begin; i < count_; ++i) for (int k = 0; k < 3; ++k) {
        double& a = back(i).angle[k];
        a = i < begin + gap ? level[k] : a + turn.angle[k];
    }
}

/// Compares the last moment with the time half a second before.
bool MountWatch::tooFast() const {
    constexpr int now = 5, before = 25, size = 20;
    if (unsure_ > 0) return false;
    for (int i = 0; i < before + size; i += 5) if (!back(i).standing && back(i).speed < 8) return false;
    for (int k = 0; k < 3; ++k) {
        double way = 0, felt = 0;
        for (int i = 0; i < now; ++i) { way += back(i).angle[k] / now; felt += back(i).gyro[k] / now; }
        for (int i = 0; i < size; ++i) { way -= back(before + i).angle[k] / size; felt -= back(before + i).gyro[k] / size; }
        if (std::fabs(way) > kTooFast[k] && felt * way > 0.5 * way * way) return true;
    }
    return false;
}

bool MountWatch::tipped() const {
    constexpr int now = 10, from = 30, to = 100;
    constexpr double most[] = {1.2 * kDegree, 0, 1.8 * kDegree};
    if (count_ <= to) return false;
    for (int k : {PITCH, ROLL}) {
        double level = 0;
        for (int i = 0; i < now; ++i) level += back(i).gyro[k] / now;
        for (int i = from; i <= to; i += 5)
            if (back(i).standing && std::fabs(level - back(i).gyro[k]) > most[k]) return true;
    }
    return false;
}

bool MountWatch::farAway() const {
    double most = 0;
    for (int k = 0; k < 3; ++k) most = std::max(most, std::fabs(angle_[k] - level_[k]));
    return held_ && most > kFar;
}

/// After HELD: waits until the phone rests and compares with the angles before.
bool MountWatch::settled(Turn& out) {
    out = Turn();
    out.t = now_ - kLong * kPeriod;
    out.score = 1;
    bool rests = count_ >= kLong;
    double away = 0;
    for (int k = 0; k < 3; ++k) {
        double sum = 0, square = 0, tilt = 0;
        for (int i = 0; i < kLong && rests; ++i) {
            const double a = back(i).angle[k] - level_[k];
            sum += a / kLong;
            square += a * a / kLong;
            tilt += (i - 0.5 * (kLong - 1)) * a;
        }
        const double trend = tilt * 12 / (static_cast<double>(kLong) * kLong);     // Change within the average
        rests = rests && std::fabs(trend) < 1.0 * kDegree && square - sum * sum < 0.25 * kDegree * kDegree;
        away = std::max(away, std::fabs(sum));
        out.angle[k] = sum;
        // Scale of the gyroscope, its offset, and what the car itself did in the meantime.
        out.sigma[k] = (k == ROLL ? 1.2 : 0.5) * kDegree + 0.05 * std::fabs(sum) + 0.1 * kDegree * held_for_;
    }
    if (!rests && held_for_ < kPatience) return false;
    mix(out);
    held_ = false;
    count_ = 0;
    out.kind = rests && away < kFar ? MountTurn::Kind::TURNED : MountTurn::Kind::LOST;
    return true;
}

bool MountWatch::found(Turn& out) {
    if (held_) return settled(out);
    if (count_ < kWindow) return false;
    if (tooFast()) {
        for (int k = 0; k < 3; ++k) {
            level_[k] = 0;
            for (int i = 0; i < kShort; ++i) level_[k] += back(kLong + i).angle[k] / kShort;
        }
        held_ = true;
        held_for_ = 0;
        count_ = 0;
        best_ = out = Turn();
        out.t = now_;
        out.kind = MountTurn::Kind::HELD;
        out.score = 1;
        return true;
    }
    Turn top;
    int  top_gap = 0;
    for (const int gap : kGaps) {
        const Turn t = compare(gap);
        if (t.odd && t.score > top.score) { top = t; top_gap = gap; }
    }
    // The step grows until the average behind it is free of the turn itself.
    if (top.score > 1.03 * best_.score) {
        best_ = top;
        best_gap_ = top_gap;
        ago_ = 0;
        return false;
    }
    if (best_.score == 0) return false;
    out = best_;
    best_ = Turn();
    if (out.kind == MountTurn::Kind::TURNED) forget(out, best_gap_, ago_);
    if (out.kind == MountTurn::Kind::LOST) count_ = 0;
    if (out.kind != MountTurn::Kind::MAYBE) return true;
    if (quiet_ > 0) return false;
    quiet_ = 3;
    return true;
}

} // namespace miles::motion
