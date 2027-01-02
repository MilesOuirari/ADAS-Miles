#include "offroad/attitude.hpp"

namespace miles::offroad {
namespace {

constexpr double kPiece = 0.1;                      ///< [s]
constexpr int    kCalmPieces = 5;
constexpr double kShakes = 0.25;                    ///< A car whose engine runs stays below [m/s²]
constexpr double kTurns = 0.7 * kDegree;            ///< [rad/s]
constexpr double kDrives = 1.0;                     ///< GPS says so: not standing, however smooth the road is [m/s]

constexpr double kWithSpeed = 5, kWithout = 10, kStanding = 0.5, kWithSlam = 1;     ///< Time constants [s]
constexpr double kLearn = 60;                       ///< The offset follows this many times slower than down does [s]
constexpr double kMostOffset = 3 * kDegree;         ///< Of a gyroscope that is not broken [rad/s]
constexpr double kOldSpeed = 3, kOldSlam = 0.3;     ///< [s]
constexpr double kHole = 0.25;                      ///< Samples missing for longer: everything begins again [s]
constexpr double kForgets = 2;                      ///< Samples missing for longer: what was known does not count any more [s]
constexpr double kBegins = 10;                      ///< [s]
constexpr double kFirst = 15 * kDegree;             ///< What braking or a bend makes of the first look [rad]
constexpr double kAlone = 10;                       ///< ... until it has passed, if no GPS tells it [s]
constexpr double kSettles = 2, kHeadStart = 0.3;    ///< Time it takes once GPS does; what was seen before counts as much as so many seconds [s]
constexpr double kShown = 0.3;                      ///< [s]

} // namespace

// ---- standing or not

D3 Calm::mean(int at, double seconds) const {
    double s[3] = {};
    int n = 0;
    const int pieces = std::min(count_, std::clamp(static_cast<int>(std::lround(seconds / kPiece)), 1, 10));
    for (int i = 1; i <= pieces; ++i) {
        const Piece& p = last_[static_cast<size_t>((next_ + 10 - i) % 10)];
        for (int k = 0; k < 3; ++k) s[k] += p.sum[at + k];
        n += p.n[at / 3];
    }
    return n ? D3(s[0] / n, s[1] / n, s[2] / n) : D3();
}

double Calm::spread(int at, int from, int to) const {
    double sum[3] = {}, squares[3] = {};
    int n = 0;
    for (int i = 1; i <= std::min(count_, kCalmPieces); ++i) {
        const Piece& p = last_[static_cast<size_t>((next_ + 10 - i) % 10)];
        for (int k = 0; k < 3; ++k) { sum[k] += p.sum[at + k]; squares[k] += p.squares[at + k]; }
        n += p.n[at / 3];
    }
    double v = 0;
    for (int k = from; k <= to && n > 1; ++k) v += std::max(0.0, squares[k] / n - sq(sum[k] / n));
    return std::sqrt(v);
}

bool Calm::step(Time t, bool has_gyro) {
    if (t < began_ || t > began_ + 1) { const bool first = began_ < -1e17; *this = Calm(); began_ = t; return !first; }
    if (t < began_ + kPiece) return false;
    const double took = t - began_;
    began_ = t;
    last_[static_cast<size_t>(next_)] = now_;
    now_ = {};
    next_ = (next_ + 1) % 10;
    count_ = std::min(count_ + 1, 10);
    shaking_ = spread(0, 2, 2);
    calm_ = count_ >= kCalmPieces && spread(0, 0, 2) < kShakes && (!has_gyro || spread(3, 0, 2) < kTurns);
    calm_for_ = calm_ ? (calm_for_ > 0 ? calm_for_ + took : kCalmPieces * kPiece) : 0;
    return true;
}

// ---- down and turning

void Attitude::reset() {
    const D3 forward = forward_;
    *this = Attitude();
    forward_ = forward;
}

void Attitude::forget(Time t) {
    first_ = t;
    told_ = -1e18;
    stood_ = false;
}

void Attitude::setOffset(const D3& offset) {
    if (offset.norm() < kMostOffset && !offset_known_) offset_ = offset;
}

void Attitude::tidy() {
    down_ = down_.unit();
    ahead_ = (ahead_ - down_ * ahead_.dot(down_)).unit();
}

void Attitude::pull(const D3& towards, double part) {
    const D3 turn = down_.cross(towards) * part;
    down_ = turned(down_, turn);
    ahead_ = turned(ahead_, turn);
}

bool Attitude::hasSpeed() const { return t_ - speed_.t < kOldSpeed && t_ > speed_.t - 1 && (standing_ || !turns() || rolling_.likely() != 0); }

D3 Attitude::ownMotion() const {
    if (standing_ || !hasSpeed()) return {};
    // Forward is where the wheels roll: the part of it that points into the ground does not count. Backwards, everything is the other way round.
    const D3 ahead = forward_ * (rolling_.likely() < 0 ? -1.0 : 1.0);
    return ahead * speed_.gain + rate_.cross(ahead * speed_.v);
}

bool Attitude::settled() const {
    return stood_ || (told_ > -1e17 && t_ - told_ > kSettles) || t_ - first_ > kAlone;
}

void Attitude::step(Time t, double dt) {
    const bool fresh = t - last_accel_ < 0.1;
    if (calm_.step(t, turns())) {
        const bool drives = t - speed_.t < 2 && speed_.v > kDrives;
        standing_ = calm_.calm() && !drives;
        stood_ = stood_ || (standing_ && known_ && calm_.calmFor() > 0.9);
        // A standing car does not turn: what the gyroscope shows then is its offset. Only after a while, because one that
        // rolls off slowly looks the same at first.
        if (standing_ && turns() && calm_.calmFor() > 0.9) {
            const D3 seen = calm_.rate(0.5);
            if (seen.norm() < kMostOffset) {
                offset_ = offset_ + (seen - offset_) * (offset_known_ ? 0.1 : 1);
                offset_known_ = true;
            }
        }
    }
    if (fresh && standing_) rolling_.stands(t, force_);
    else if (fresh) rolling_.add(dt, force_, forward_);
    if (known_ && fresh && t - last_slam_ > kOldSlam) {
        const D3 m = ownMotion() - force_;
        const double size = m.norm();
        if (size > 5 && size < 15) {
            double time = !turns() ? 1 : standing_ ? kStanding : hasSpeed() ? kWithSpeed : kWithout;
            time = std::min(time, std::max(0.02, t - began_));      // the first samples count all the same
            // What was seen before anybody knew the speed may be a braking: the mean begins again.
            if (!stood_ && told_ > -1e17) time = std::min(time, kHeadStart + std::max(0.0, t - told_));
            const D3 to = m * (1 / size), e = down_.cross(to);
            pull(to, std::min(1.0, dt / time));
            if (turns() && !standing_ && t - began_ > kBegins) {
                offset_ = offset_ + e * (dt / (time * kLearn));
                const double n = offset_.norm();
                if (n > kMostOffset) offset_ = offset_ * (kMostOffset / n);
            }
        }
    }
    tidy();
    shown_ = (shown_ + (down_ - shown_) * share(dt, kShown)).unit();
    past_[past_at_++ % past_.size()] = {t, down_};
}

void Attitude::accel(Time t, const D3& force) {
    if (!(t > last_accel_) && t > last_accel_ - 1) return;          // the same one again
    force_ = force;
    last_accel_ = t;
    calm_.accel(force);
    if (!known_) {
        if (force.norm() < 5 || force.norm() > 15) return;
        down_ = shown_ = (force * -1.0).unit();
        // Any horizontal direction will do; straight ahead unless the phone looks up or down.
        ahead_ = std::fabs(down_.x) < 0.95 ? D3(1, 0, 0) : D3(0, 0, 1);
        tidy();
        known_ = true;
        began_ = first_ = t_ = t;
        return;
    }
    if (t - last_gyro_ > 0.5 || !turns()) {                         // no gyroscope: as good as it gets
        const double dt = t - t_;
        if (dt <= 0 || dt > 1) { if (dt > 1 || dt < -1) { if (std::fabs(dt) > kForgets) forget(t); t_ = t; began_ = t; } return; }
        rate_ = last_rate_ = {};
        if (turns()) last_gyro_ = -1e18;
        t_ = t;
        step(t, dt);
    }
}

void Attitude::gyro(Time t, const D3& rate) {
    if (!(t > last_gyro_) && t > last_gyro_ - 1) return;
    calm_.gyro(rate);
    const double dt = t - t_;
    const bool hole = !turns() || t - last_gyro_ > kHole || t < last_gyro_;
    last_gyro_ = t;
    if (!known_) { last_rate_ = rate; return; }
    if (hole) {                                                     // nobody knows how far it turned meanwhile
        began_ = t;
        rolling_.reset();
        if (std::fabs(dt) > kForgets) forget(t);
    }
    if (!hole && dt > 0) {
        rate_ = (rate + last_rate_) * 0.5 - offset_;
        const D3 turn = rate_ * -dt;                                // what stands still turns the other way for the phone
        down_ = turned(down_, turn);
        ahead_ = turned(ahead_, turn);
        rolling_.turn(turn);
    }
    last_rate_ = rate;
    t_ = t;
    step(t, std::clamp(dt, 0.0, 0.05));
    rate_ = rate - offset_;
}

void Attitude::gps(const GpsFix& fix) {
    if (!fix.has_speed || !std::isfinite(fix.speed) || fix.speed < 0 || !std::isfinite(fix.t)) return;
    const double dt = fix.t - speed_.t;
    if (dt <= 0 && dt > -5) return;
    rolling_.gps(fix.t, static_cast<double>(fix.speed), down_);
    const bool usable = !turns() || rolling_.likely() != 0 || fix.speed < 1;       // a slow one that may go backwards tells nothing yet
    if (known_ && told_ < -1e17 && dt > 0.2 && dt < kOldSpeed && usable) told_ = t_;
    const double gain = dt > 0.2 && dt < kOldSpeed ? std::clamp((static_cast<double>(fix.speed) - speed_.v) / dt, -10.0, 10.0) : 0;
    speed_ = {fix.t, fix.speed, gain};
}

void Attitude::slam(Time t, const D3& down, double sigma) {
    if (!known_ || !down.finite() || std::fabs(down.norm() - 1) > 0.1) return;
    D3 then = down_;
    double best = 0.03;
    for (const Past& p : past_) if (std::fabs(p.t - t) < best) { best = std::fabs(p.t - t); then = p.down; }
    if (best >= 0.03 && std::fabs(t - t_) > 0.1) return;
    const double since = std::clamp(t - last_slam_, 0.0, 0.5);
    last_slam_ = t;
    slam_sigma_ = sigma;
    // The difference belongs to that moment; it is small, so it is the same turn now.
    const D3 turn = then.cross(down) * std::min(1.0, since / kWithSlam);
    down_ = turned(down_, turn);
    ahead_ = turned(ahead_, turn);
    tidy();
}

double Attitude::sigma() const {
    if (!known_) return static_cast<double>(kInf);
    if (t_ - last_slam_ < kOldSlam && t_ - began_ > 3) return std::max(0.5 * kDegree, std::isfinite(slam_sigma_) ? slam_sigma_ : 1.5 * kDegree);
    if (standing_) return 1.0 * kDegree;
    if (!settled()) return kFirst;
    if (!turns() || t_ - began_ < kBegins) return 4 * kDegree;
    return (hasSpeed() ? 1.5 : 2.5) * kDegree;
}

} // namespace miles::offroad
