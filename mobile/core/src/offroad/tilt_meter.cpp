#include "miles/offroad.hpp"
#include "offroad/attitude.hpp"
#include <mutex>

namespace miles {

using namespace offroad;

namespace {

constexpr double kStill = 1.0;                      ///< Standing for this long before zero may be set [s]
constexpr double kOld = 1.0;                        ///< Samples ended: nothing is known [s]
constexpr double kMostMount = 60 * kDegree;         ///< A phone that lies flat cannot tell ahead from up
constexpr double kDrift = 0.04 * kDegree, kDriftUnknown = 0.3 * kDegree;       ///< Of the heading, offset learned or not [rad/s]

/// Lean of the axes that see "down" like this.
void lean(const D3& down, double& side, double& nose) {
    side = std::atan2(down.y, down.z);
    nose = std::asin(std::clamp(-down.x, -1.0, 1.0));
}

} // namespace

struct TiltMeter::Impl {
    mutable std::mutex mutex;
    Attitude attitude;
    TiltZero zero;
    uint32_t resets = 0;

    /// From the axes of the phone into those of the car.
    D3 toCar(const D3& v) const {
        const double s = zero.side, n = zero.nose, y = zero.yaw;
        const double y1 = v.y * std::cos(s) - v.z * std::sin(s), z1 = v.y * std::sin(s) + v.z * std::cos(s);
        const double x2 = v.x * std::cos(n) + z1 * std::sin(n), z2 = -v.x * std::sin(n) + z1 * std::cos(n);
        return {x2 * std::cos(y) - y1 * std::sin(y), x2 * std::sin(y) + y1 * std::cos(y), z2};
    }
    /// The driving direction in the axes of the phone: the way back of toCar for (1, 0, 0).
    D3 forward() const {
        const double s = zero.side, n = zero.nose, y = zero.yaw;
        const double x = std::cos(y), y1 = -std::sin(y), z1 = x * std::sin(n);
        return {x * std::cos(n), y1 * std::cos(s) + z1 * std::sin(s), -y1 * std::sin(s) + z1 * std::cos(s)};
    }
    void setZero(const TiltZero& z) {
        const bool fine = std::isfinite(z.side) && std::isfinite(z.nose) && std::isfinite(z.yaw) &&
                          std::fabs(z.side) < kMostMount && std::fabs(z.nose) < kMostMount && std::fabs(z.yaw) < kMostMount;
        zero = fine ? z : TiltZero();
        attitude.setForward(forward());
    }
};

TiltMeter::TiltMeter() : impl_(new Impl) {}
TiltMeter::~TiltMeter() = default;

void TiltMeter::reset() {
    Impl& m = *impl_;
    const std::lock_guard<std::mutex> lock(m.mutex);
    m.zero = {};
    m.attitude.setForward({1, 0, 0});
    m.attitude.reset();                             // other axes: the offset of the gyroscope lies elsewhere too
    ++m.resets;
}

void TiltMeter::accel(Time t, const Vec3& force) {
    if (!std::isfinite(t) || !finite(force)) return;
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->attitude.accel(t, D3(force));
}

void TiltMeter::gyro(Time t, const Vec3& rate) {
    if (!std::isfinite(t) || !finite(rate)) return;
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->attitude.gyro(t, D3(rate));
}

void TiltMeter::gps(const GpsFix& fix) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->attitude.gps(fix);
}

void TiltMeter::slam(const SlamPose& pose) {
    if (pose.state != SlamState::TRACKING || !std::isfinite(pose.t)) return;
    const auto axes = bodyAxes(pose);
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->attitude.slam(pose.t, {axes[0][2], axes[1][2], axes[2][2]}, static_cast<double>(pose.tilt_sigma));
}

void TiltMeter::setZero(const TiltZero& zero) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->setZero(zero);
}

void TiltMeter::setYaw(float yaw) {
    if (!std::isfinite(yaw) || std::fabs(yaw) > kMostMount) return;
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    TiltZero z = impl_->zero;
    z.yaw = yaw;
    impl_->setZero(z);
}

bool TiltMeter::zeroNow(Time t) {
    Impl& m = *impl_;
    const std::lock_guard<std::mutex> lock(m.mutex);
    const Attitude& a = m.attitude;
    if (!a.known() || a.stoodFor() < kStill || std::fabs(t - a.time()) > kOld) return false;
    double side, nose;
    lean((a.calm().force(1) * -1.0).unit(), side, nose);
    if (std::fabs(side) > kMostMount || std::fabs(nose) > kMostMount) return false;
    TiltZero z = m.zero;
    z.side = static_cast<float>(side);
    z.nose = static_cast<float>(nose);
    z.set = true;
    m.setZero(z);
    return true;
}

TiltZero TiltMeter::zero() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->zero;
}

Tilt TiltMeter::at(Time t) const {
    const Impl& m = *impl_;
    const std::lock_guard<std::mutex> lock(m.mutex);
    Tilt r;
    r.t = t;
    r.zeroed = m.zero.set;
    if (!m.attitude.known() || !(t < m.attitude.time() + kOld)) return r;
    double side, nose;
    lean(m.toCar(m.attitude.shown()), side, nose);
    r.side = static_cast<float>(side);
    r.nose = static_cast<float>(nose);
    r.sigma = static_cast<float>(m.attitude.sigma());
    return r;
}

bool TiltMeter::standing() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->attitude.known() && impl_->attitude.stoodFor() >= kStill;
}

void TiltMeter::setRolling(int way) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->attitude.setRolling(way);
}

int TiltMeter::rolling() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->attitude.rolls();
}

SlamPose TiltMeter::held(Time t) const {
    const Impl& m = *impl_;
    const std::lock_guard<std::mutex> lock(m.mutex);
    const Attitude& a = m.attitude;
    SlamPose p;
    p.t = t;
    p.piece = m.resets;
    if (!a.known() || !(t < a.time() + kOld)) return p;
    // Columns of the turn: the level axes seen from the phone are its rows.
    const D3 x = a.level(), z = a.down(), y = z.cross(x);
    const double trace = x.x + y.y + z.z;
    double w, i, j, k;
    if (trace > 0) {
        const double s = 2 * std::sqrt(1 + trace);
        w = s / 4; i = (z.y - y.z) / s; j = (x.z - z.x) / s; k = (y.x - x.y) / s;
    } else if (x.x > y.y && x.x > z.z) {
        const double s = 2 * std::sqrt(std::max(0.0, 1 + x.x - y.y - z.z));
        w = (z.y - y.z) / s; i = s / 4; j = (x.y + y.x) / s; k = (x.z + z.x) / s;
    } else if (y.y > z.z) {
        const double s = 2 * std::sqrt(std::max(0.0, 1 + y.y - x.x - z.z));
        w = (x.z - z.x) / s; i = (x.y + y.x) / s; j = s / 4; k = (y.z + z.y) / s;
    } else {
        const double s = 2 * std::sqrt(std::max(0.0, 1 + z.z - x.x - y.y));
        w = (y.x - x.y) / s; i = (x.z + z.x) / s; j = (y.z + z.y) / s; k = s / 4;
    }
    p.turn = {w, i, j, k};
    const D3 r = a.rate();
    p.rate = {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.z)};
    p.standing = a.standing();
    p.tilt_sigma = static_cast<float>(a.sigma());
    if (a.turns()) p.heading_sigma = static_cast<float>(std::hypot(0.5 * kDegree, (a.offsetKnown() ? kDrift : kDriftUnknown) * (a.time() - a.began())));
    return p;
}

void TiltMeter::setOffset(const Vec3& offset) {
    if (!finite(offset)) return;
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->attitude.setOffset(D3(offset));
}

Vec3 TiltMeter::offset() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    const D3 o = impl_->attitude.offset();
    return {static_cast<float>(o.x), static_cast<float>(o.y), static_cast<float>(o.z)};
}

float TiltMeter::shaking() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return static_cast<float>(impl_->attitude.calm().shaking());
}

} // namespace miles
