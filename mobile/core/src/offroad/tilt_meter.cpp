// Placeholder: lets everything link until the real file is there. Replace it completely.
#include "miles/offroad.hpp"
namespace miles {
struct TiltMeter::Impl { TiltZero zero; };
TiltMeter::TiltMeter() : impl_(new Impl) {}
TiltMeter::~TiltMeter() = default;
void TiltMeter::reset() {}
void TiltMeter::accel(Time, const Vec3&) {}
void TiltMeter::gyro(Time, const Vec3&) {}
void TiltMeter::gps(const GpsFix&) {}
void TiltMeter::slam(const SlamPose&) {}
void TiltMeter::setZero(const TiltZero& z) { impl_->zero = z; }
bool TiltMeter::zeroNow(Time) { return false; }
TiltZero TiltMeter::zero() const { return impl_->zero; }
Tilt TiltMeter::at(Time t) const { Tilt a; a.t = t; return a; }
} // namespace miles
