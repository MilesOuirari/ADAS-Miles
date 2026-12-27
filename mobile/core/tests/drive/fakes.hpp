#ifndef MILES_TESTS_FAKES_HPP
#define MILES_TESTS_FAKES_HPP

/**
 * Stand-ins for all parts the engine uses, linked instead of the real ones. The
 * test decides what they answer, how long they take, and sees what was asked.
 */

#include "miles/detector.hpp"
#include "miles/motion.hpp"
#include "miles/road.hpp"
#include "miles/signs.hpp"
#include "miles/tracker.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>

namespace fake {

// Answers. Atomic, because tests change them while the vision thread runs.
inline std::atomic<int>   detector_ms{0};           ///< How long one look takes
inline std::atomic<float> gap{40}, closing{0};      ///< The one car ahead at the time of the picture
inline std::atomic<bool>  car{true}, reliable{true};
inline std::atomic<bool>  learning{false};           ///< The calibration never finishes
inline std::atomic<int>   limit{0};
inline std::atomic<float> drift{0};                  ///< How far the car is right of its usual place in the lane [m]
inline std::atomic<int>   sight{0};

// Questions.
inline std::atomic<int>   looks{0}, crops{0}, sign_looks{0}, lane_looks{0}, resets{0}, restored{0};
inline std::atomic<int>   picture_width{0};
inline std::atomic<float> own_width{0};
inline std::atomic<float> tracker_line{0};           ///< Left lane border the tracker was given

inline void clear() {
    detector_ms = 0; gap = 40; closing = 0; car = true; reliable = true; learning = false; limit = 0; sight = 0; drift = 0;
    looks = crops = sign_looks = lane_looks = resets = restored = 0;
}

} // namespace fake

namespace miles {

struct Detector::Impl { bool loaded = false; };
Detector::Detector() : impl_(std::make_unique<Impl>()) {}
Detector::~Detector() = default;
bool Detector::load(const std::string& path, int) { return impl_->loaded = path == "good"; }
bool Detector::loaded() const { return impl_->loaded; }
Box Detector::roadCrop(const Intrinsics& cam, const CameraPose&, float) {
    return {0.25f * static_cast<float>(cam.width), 0, 0.75f * static_cast<float>(cam.width), 0.5f * static_cast<float>(cam.height)};
}
std::vector<Detection> Detector::run(const Image& image, const Box& crop) {
    ++fake::looks;
    fake::crops += crop.width() > 0;
    fake::picture_width = image.width();
    std::this_thread::sleep_for(std::chrono::milliseconds(fake::detector_ms.load()));
    if (!fake::car) return {};
    Detection d;
    d.score = 0.9f;
    d.box = {100, 200, 140, 230};
    return {d};
}

/// Reports the detection as one car, number = how many pictures there were.
struct Tracker::Impl { Time t = 0; bool seen = false; Box box; uint32_t id = 1; };
Tracker::Tracker(const VehicleShape& own) : impl_(std::make_unique<Impl>()) { setOwnCar(own); }
Tracker::~Tracker() = default;
void Tracker::setOwnCar(const VehicleShape& own) { fake::own_width = own.width; }
void Tracker::reset() { impl_->seen = false; ++fake::resets; }
void Tracker::update(Time t, const Intrinsics&, const CameraPose&, const EgoMotion&, const LaneState& lanes, const std::vector<Detection>& d) {
    impl_->t = t;
    fake::tracker_line = lanes.left.c0;
    impl_->seen = !d.empty();
    if (impl_->seen) impl_->box = d[0].box;
}
std::vector<Track> Tracker::tracks(Time) const {
    if (!impl_->seen) return {};
    Track near, far;
    near.id = impl_->id;
    near.x = fake::gap; near.vx = -fake::closing; near.age = 5; near.sigma_x = 1;
    near.in_path = true; near.reliable = fake::reliable; near.box = impl_->box;
    near.ttc = near.vx < 0 ? near.x / -near.vx : kInf;
    far = near;
    far.id = 2; far.x = near.x + 5; far.y = 3.5f; far.vx = -60; far.in_path = false;       // will pass the first one
    return {near, far};
}
uint32_t Tracker::leadId() const { return impl_->seen ? impl_->id : 0; }

struct SignReader::Impl { bool loaded = false; std::vector<SignSighting> none; };
SignReader::SignReader() : impl_(std::make_unique<Impl>()) {}
SignReader::~SignReader() = default;
bool SignReader::load(const std::string& path, int) { return impl_->loaded = path == "signs"; }
void SignReader::reset() {}
SpeedLimit SignReader::update(const Image&, const EgoMotion&, const CameraPose&) {
    ++fake::sign_looks;
    SpeedLimit l;
    l.kmh = fake::limit;
    l.confidence = l.kmh ? 1.0f : 0.0f;
    return l;
}
const std::vector<SignSighting>& SignReader::sightings() const { return impl_->none; }

struct LaneFinder::Impl {};
LaneFinder::LaneFinder() = default;
LaneFinder::~LaneFinder() = default;
void LaneFinder::reset() {}
bool LaneFinder::vanishingPoint(float&, float&, float&) const { return false; }
LaneState LaneFinder::update(const Image&, const CameraPose&, const EgoMotion&) {
    ++fake::lane_looks;
    LaneState l;
    l.left.c0 = -1.5f - fake::drift; l.right.c0 = 2.0f - fake::drift;
    l.left.c1 = l.right.c1 = 0.01f;
    l.left.x_end = l.right.x_end = 60;
    l.left.confidence = l.right.confidence = 1;
    l.width = 3.5f;
    l.valid = true;
    return l;
}

struct Calibrator::Impl { CameraPose pose; };
Calibrator::Calibrator() : impl_(std::make_unique<Impl>()) {}
Calibrator::~Calibrator() = default;
void Calibrator::reset() { impl_->pose = CameraPose(); }
void Calibrator::restore(const CameraPose& p) { impl_->pose = p; ++fake::restored; }
void Calibrator::update(const Image&, const LaneFinder&, const LaneState&, const EgoMotion&, const MotionFilter&) {
    if (fake::learning) return;
    impl_->pose.progress = std::min(1.0f, impl_->pose.progress + 0.25f);
    impl_->pose.valid = impl_->pose.progress >= 1;
}
CameraPose Calibrator::pose() const { return impl_->pose; }

struct SightCheck::Impl {};
SightCheck::SightCheck() = default;
SightCheck::~SightCheck() = default;
void SightCheck::reset() {}
void SightCheck::setPose(const CameraPose&) {}
Visibility SightCheck::update(const Image&, const EgoMotion&) { return {static_cast<Sight>(fake::sight.load()), SightReason::NONE}; }

/// Speed straight from GPS; not safe for several threads, like the real one.
struct MotionFilter::Impl { EgoMotion e; long samples = 0; };
MotionFilter::MotionFilter() : impl_(std::make_unique<Impl>()) {}
MotionFilter::~MotionFilter() = default;
void MotionFilter::reset() { *impl_ = Impl(); }
void MotionFilter::pushImu(Time t, const Vec3& a, const Vec3& g) { impl_->e.t = t; impl_->e.accel = a.x; impl_->e.yaw_rate = g.z; ++impl_->samples; }
void MotionFilter::pushGps(const GpsFix& f) { impl_->e.speed = f.speed; impl_->e.speed_sigma = 0.2f; impl_->e.gps_ok = true; impl_->e.lat = f.lat; impl_->e.lon = f.lon; }
void MotionFilter::pushPressure(Time, float) {}
EgoMotion MotionFilter::at(Time t) const { EgoMotion e = impl_->e; e.t = t; return e; }
bool MotionFilter::mountAngles(float&, float&) const { return impl_->samples > 0; }

} // namespace miles

#endif
