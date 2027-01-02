// Placeholder: lets everything link until the real file is there. Replace it completely.
#include "miles/slam.hpp"
namespace miles {
struct Slam::Impl { SlamSetup setup; };
Slam::Slam() : impl_(new Impl) {}
Slam::~Slam() = default;
void Slam::start(const SlamSetup& s) { impl_->setup = s; }
void Slam::stop() {}
void Slam::reset(const SlamSetup& s) { impl_->setup = s; }
void Slam::accel(Time, const Vec3&) {}
void Slam::gyro(Time, const Vec3&) {}
void Slam::gps(const GpsFix&) {}
void Slam::speedHint(Time, float, float) {}
bool Slam::offer(const Picture&, float, float) { return false; }
void Slam::setTier(int) {}
SlamPose Slam::at(Time t) const { SlamPose p; p.t = t; return p; }
std::shared_ptr<const SlamView> Slam::view(Time) const { return nullptr; }
std::shared_ptr<const SlamView> Slam::view() const { return nullptr; }
SlamSetup Slam::learned() const { return impl_->setup; }
SlamTimes Slam::times() const { return {}; }
} // namespace miles
