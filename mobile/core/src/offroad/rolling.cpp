#include "offroad/rolling.hpp"

namespace miles::offroad {
namespace {

constexpr double kSlow = 0.7;                       ///< Slower than this the car may have changed its direction [m/s]
constexpr double kStill = 0.4;                      ///< The noise of a standing GPS [m/s]
constexpr double kLongest = 10;                     ///< Then the sum says nothing any more [s]
constexpr double kLeast = 0.6, kDrift = 0.15, kRoughDrift = 0.4;        ///< What it has to be above [m/s], [m/s per second]
constexpr double kOff = 0.6, kOffPart = 0.4;        ///< How far it may be from the speed of GPS, which comes late [m/s], share of it

} // namespace

void Rolling::begin(Time t, double speed, const D3& rest, bool rough) {
    from_ = t;
    speed_ = speed;
    rest_ = rest;
    rough_ = rough;
    open_ = true;
    way_ = 0;
}

void Rolling::stands(Time t, const D3& force) {
    // One that rolls off very gently looks as if it stood: what is felt now may already be the driving, so it only counts slowly.
    const double dt = open_ && !rough_ && way_ == 0 ? std::clamp(t - from_, 0.0, 1.0) : 1;
    begin(t, 0, open_ && !rough_ ? rest_ + (force - rest_) * share(dt, 0.5) : force, false);
    size_ = rest_.norm();
    slow_ = true;
}

void Rolling::add(double dt, const D3& force, const D3& forward) {
    if (open_) speed_ += (force - rest_).dot(forward) * dt;
}

void Rolling::gps(Time t, double speed, const D3& down) {
    if (!std::isfinite(speed) || speed < 0) return;
    if (speed > kMostBack) { way_ = 1; open_ = false; slow_ = false; return; }
    if (speed < kSlow) {
        const bool good = open_ && t - from_ < (rough_ ? kLongest : kLongest / 2);       // the one from standing is the better one
        if (!slow_) begin(t, way_ * speed, down * -size_, true);
        else if (!good || (rough_ && speed < kStill && std::fabs(speed_) < kStill)) begin(t, 0, down * -size_, true);
        slow_ = true;
        return;
    }
    slow_ = false;
    if (way_ != 0 || !open_) return;
    const double age = t - from_, felt = std::fabs(speed_);
    if (age > kLongest) { open_ = false; return; }
    if (felt > kLeast + (rough_ ? kRoughDrift : kDrift) * std::max(0.0, age) && std::fabs(felt - speed) < kOff + kOffPart * speed) way_ = speed_ > 0 ? 1 : -1;
}

} // namespace miles::offroad
