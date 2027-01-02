// Placeholder: lets everything link until the real file is there. Replace it completely.
#include "slam/estimator.hpp"
namespace miles::slam {
struct Estimator::Impl { SlamSetup setup; SlamPose pose; std::vector<Placed> none; };
Estimator::Estimator() : impl_(new Impl) {}
Estimator::~Estimator() = default;
void Estimator::start(const SlamSetup& s) { impl_->setup = s; }
void Estimator::reset(const SlamSetup& s) { impl_->setup = s; }
void Estimator::accel(Time, const Vec3&) {}
void Estimator::gyro(Time, const Vec3&) {}
void Estimator::gps(const GpsFix&) {}
void Estimator::speedHint(Time, float, float) {}
std::array<double, 9> Estimator::cameraTurn(Time, Time) const { return {{1, 0, 0, 0, 1, 0, 0, 0, 1}}; }
bool Estimator::covers(Time) const { return true; }
void Estimator::add(const Tracks& tracks) { impl_->pose.t = tracks.t; }
const SlamPose& Estimator::pose() const { return impl_->pose; }
SlamPose Estimator::ahead(Time t) const { SlamPose p = impl_->pose; p.t = t; return p; }
const std::vector<Placed>& Estimator::placed() const { return impl_->none; }
float Estimator::lensHeight() const { return 0; }
SlamSetup Estimator::learned() const { return impl_->setup; }
float Estimator::windowMs() const { return 0; }
} // namespace miles::slam
