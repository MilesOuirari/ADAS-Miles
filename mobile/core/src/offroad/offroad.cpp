// Placeholder: lets everything link until the real files are there. Replace it completely.
#include "miles/offroad.hpp"
#include <algorithm>
#include <limits>
namespace miles {
struct OffRoad::Impl { OffRoadConfig config; };
OffRoad::OffRoad() : impl_(new Impl) {}
OffRoad::~OffRoad() = default;
bool OffRoad::start(const OffRoadConfig& c) { impl_->config = c; return true; }
void OffRoad::stop(bool) {}
void OffRoad::reset(const SlamSetup& s) { impl_->config.slam = s; impl_->config.zero = {}; }
void OffRoad::accel(Time, const Vec3&) {}
void OffRoad::gyro(Time, const Vec3&) {}
void OffRoad::gps(const GpsFix&) {}
void OffRoad::pressure(Time, float) {}
bool OffRoad::offer(const Picture&, float, float) { return false; }
bool OffRoad::wantsImage(Time) const { return false; }
void OffRoad::look(const Image&, float) {}
void OffRoad::setTier(int) {}
bool OffRoad::zeroNow(Time) { return false; }
void OffRoad::goBack(bool) {}
bool OffRoad::at(Time, OffRoadState&) const { return false; }
std::shared_ptr<const WayLine> OffRoad::line() const { return std::make_shared<WayLine>(); }
std::shared_ptr<const TerrainSheet> OffRoad::terrain() const { return nullptr; }
SlamSetup OffRoad::setup() const { return impl_->config.slam; }
TiltZero OffRoad::zero() const { return impl_->config.zero; }
void packOffRoad(const OffRoadState& s, double* out) {
    std::fill(out, out + OR_SIZE, std::numeric_limits<double>::quiet_NaN());
    out[OR_VERSION] = kOffRoadVersion;
    out[OR_TIME] = s.t;
}
void keepOffRoad(const SlamSetup&, const TiltZero&, float* out) { std::fill(out, out + kOffRoadKept, 0.f); }
bool takeOffRoad(const float*, int, SlamSetup&, TiltZero&) { return false; }
} // namespace miles
