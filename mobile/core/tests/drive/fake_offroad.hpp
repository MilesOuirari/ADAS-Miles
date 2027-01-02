#ifndef MILES_TESTS_FAKE_OFFROAD_HPP
#define MILES_TESTS_FAKE_OFFROAD_HPP

/// Stand-ins for the off-road mode and the road network, linked instead of the real ones: they only note what the engine asks of them.

#include "miles/offroad.hpp"
#include "miles/road_net.hpp"
#include <atomic>

namespace fake {

inline std::atomic<int>   open{0};                           ///< Modes that were started and not stopped
inline std::atomic<int>   offers{0}, ground_looks{0}, accels{0}, gyros{0}, fixes{0}, pressures{0}, forgotten{0}, rough_tier{-1};
inline std::atomic<int>   kept{0}, thrown{0};                 ///< Ways when a mode ended
inline std::atomic<float> horizon{-1}, exposure{0}, readout{0}, lens_height{-1}, yaw{-9};
inline std::atomic<bool>  wants{false}, opens{true};
inline std::atomic<int>   picture_rgb{0};                     ///< Bytes with colour in the last look
inline std::atomic<int>   opening_ms{0};

inline void clearOffRoad() {
    offers = ground_looks = accels = gyros = fixes = pressures = forgotten = kept = thrown = picture_rgb = opening_ms = 0;
    rough_tier = -1; horizon = lens_height = -1; yaw = -9; exposure = readout = 0; wants = false; opens = true;
}

} // namespace fake

namespace miles {

struct OffRoad::Impl { std::atomic<bool> running{false}; SlamSetup setup; TiltZero zero; };
OffRoad::OffRoad() : impl_(std::make_unique<Impl>()) {}
OffRoad::~OffRoad() { stop(true); }
bool OffRoad::start(const OffRoadConfig& c) {
    std::this_thread::sleep_for(std::chrono::milliseconds(fake::opening_ms.load()));
    if (!fake::opens) return false;
    impl_->setup = c.slam;
    impl_->zero = c.zero;
    ++fake::open;
    return impl_->running = true;
}
void OffRoad::stop(bool keep_way) {
    if (!impl_->running.exchange(false)) return;
    --fake::open;
    ++(keep_way ? fake::kept : fake::thrown);
}
void OffRoad::reset(const SlamSetup& s) { ++fake::forgotten; fake::lens_height = s.lens_height; }
void OffRoad::accel(Time, const Vec3&) { ++fake::accels; }
void OffRoad::gyro(Time, const Vec3&) { ++fake::gyros; }
void OffRoad::gps(const GpsFix&) { ++fake::fixes; }
void OffRoad::pressure(Time, float) { ++fake::pressures; }
bool OffRoad::offer(const Picture&, float exposure, float readout) { ++fake::offers; fake::exposure = exposure; fake::readout = readout; return true; }
bool OffRoad::wantsImage(Time) const { return fake::wants; }
void OffRoad::look(const Image& image, float horizon) { ++fake::ground_looks; fake::horizon = horizon; fake::picture_rgb = static_cast<int>(image.rgb.size()); }
void OffRoad::setTier(int tier) { fake::rough_tier = tier; }
bool OffRoad::zeroNow(Time) { return true; }
void OffRoad::setYaw(float yaw) { fake::yaw = yaw; }
void OffRoad::goBack(bool) {}
void OffRoad::newWay() {}
bool OffRoad::at(Time t, OffRoadState& out) const { out = OffRoadState(); out.t = t; return impl_->running; }
std::shared_ptr<const WayLine> OffRoad::line() const { return std::make_shared<WayLine>(); }
std::shared_ptr<const TerrainSheet> OffRoad::terrain() const { return nullptr; }
SlamSetup OffRoad::setup() const { return impl_->setup; }
TiltZero OffRoad::zero() const { return impl_->zero; }

/// 15 m/s straight on.
struct RoadNet::Impl { bool loaded = false; };
RoadNet::RoadNet() : impl_(std::make_unique<Impl>()) {}
RoadNet::~RoadNet() = default;
bool RoadNet::load(const std::string& path, int) { return impl_->loaded = path == "road"; }
bool RoadNet::loaded() const { return impl_->loaded; }
void RoadNet::reset() {}
bool RoadNet::run(const Picture& p, const CameraPose&, RoadLook& out) { out = RoadLook(); out.t = p.t; out.motion.speed = 15; out.motion.speed_sigma = 0.3f; return true; }
float RoadNet::milliseconds() const { return 0; }

} // namespace miles

#endif
