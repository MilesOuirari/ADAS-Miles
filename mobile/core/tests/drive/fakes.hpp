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
#include "miles/surroundings.hpp"
#include "miles/tracker.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>

namespace fake {

constexpr int kSceneWidth = 960;                     ///< Of the pictures the street network gets

// Answers. Atomic, because tests change them while the vision thread runs.
inline std::atomic<int>   detector_ms{0};           ///< How long one look takes
inline std::atomic<float> gap{40}, closing{0};      ///< The one car ahead at the time of the picture
inline std::atomic<bool>  car{true}, reliable{true}, sees{true};
inline std::atomic<bool>  learning{false};           ///< The calibration never finishes
inline std::atomic<int>   limit{0};
inline std::atomic<float> drift{0};                  ///< How far the car is right of its usual place in the lane [m]
inline std::atomic<int>   sight{0};
inline std::atomic<int>   scene_ms{0};               ///< How long one look at the street takes
inline std::atomic<bool>  scene_works{true}, knows_lights{false};
inline std::atomic<int>   close_shows{-1};           ///< Surface that fills a closeup of a vehicle, -1 = nothing can be told
inline std::atomic<int>   mount_turns{0}, mount_kind{0};   ///< How often the phone was turned in its holder, and MountTurn::Kind of it
inline std::atomic<float> mount_pitch{0};            ///< By how much [rad]

// Questions.
inline std::atomic<int>   looks{0}, crops{0}, sign_looks{0}, lane_looks{0}, resets{0}, restored{0};
inline std::atomic<int>   picture_width{0};
inline std::atomic<float> own_width{0};
inline std::atomic<float> tracker_line{0};           ///< Left lane border the tracker was given
inline std::atomic<int>   closeups{0}, close_width{0}; ///< Looks at a part of the picture, and how wide the last one was
inline std::atomic<int>   scene_looks{0}, map_updates{0}, map_looks{0}, map_lights{0}, map_resets{0}, map_disorder{0};
inline std::atomic<float> map_line{0}, map_y{0};     ///< Left lane border and first road user the map was given
inline std::atomic<int>   closer{-1};                ///< Closer looks per picture that were asked for
inline std::atomic<int>   steep{0};                  ///< Filters for the own movement that expect steep ground

inline void clear() {
    detector_ms = 0; gap = 40; closing = 0; car = true; reliable = true; sees = true; learning = false; limit = 0; sight = 0; drift = 0;
    scene_ms = 0; scene_works = true; knows_lights = false; close_shows = -1; closeups = 0;
    scene_looks = map_updates = map_looks = map_lights = map_resets = map_disorder = 0; closer = -1;
    looks = crops = sign_looks = lane_looks = resets = restored = 0;
    mount_turns = mount_kind = steep = 0;
    mount_pitch = 0;
}

} // namespace fake

namespace miles {

struct Detector::Impl { bool loaded = false; std::vector<SeenLight> lights; };
Detector::Detector() : impl_(std::make_unique<Impl>()) {}
Detector::~Detector() = default;
bool Detector::load(const std::string& path, int) { return impl_->loaded = path == "good"; }
bool Detector::loadFacing(const std::string& path, int, int most) { fake::closer = path == "good" ? most : 0; return path == "good"; }
bool Detector::loaded() const { return impl_->loaded; }
bool Detector::sees() const { return impl_->loaded && fake::sees; }
bool Detector::knowsLights() const { return impl_->loaded && fake::knows_lights; }
const std::vector<SeenLight>& Detector::lights() const { return impl_->lights; }
Box Detector::roadCrop(const Intrinsics& cam, const CameraPose&, float) {
    return {0.25f * static_cast<float>(cam.width), 0, 0.75f * static_cast<float>(cam.width), 0.5f * static_cast<float>(cam.height)};
}
std::vector<Detection> Detector::run(const Image& image, const Box& crop) {
    ++fake::looks;
    fake::crops += crop.width() > 0;
    fake::picture_width = image.width();
    std::this_thread::sleep_for(std::chrono::milliseconds(fake::detector_ms.load()));
    impl_->lights.assign(fake::knows_lights ? 1 : 0, SeenLight());
    if (!fake::car || !fake::sees) return {};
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
void Calibrator::update(const Image&, const LaneFinder&, const LaneState&, const EgoMotion&, const MotionFilter&, const Direction*) {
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

struct SceneReader::Impl { bool loaded = false; };
SceneReader::SceneReader() : impl_(std::make_unique<Impl>()) {}
SceneReader::~SceneReader() = default;
bool SceneReader::load(const std::string& path, int) { return impl_->loaded = path == "scene"; }
bool SceneReader::loaded() const { return impl_->loaded; }
int  SceneReader::width() const { return impl_->loaded ? fake::kSceneWidth : 0; }
bool SceneReader::run(const Image& image, SceneLook& out) {
    ++fake::scene_looks;
    std::this_thread::sleep_for(std::chrono::milliseconds(fake::scene_ms.load()));
    out = {};
    if (image.width() < 1) return false;
    const bool works = fake::scene_works, close = image.width() < fake::picture_width;
    out.columns = out.rows = 1;
    if (close && fake::close_shows >= 0) { out.columns = fake::kSceneWidth / 4; out.rows = out.columns * 3 / 5; }
    out.area = {0, 0, static_cast<float>(image.width()), static_cast<float>(image.height())};
    out.surface.assign(static_cast<size_t>(out.columns * out.rows), static_cast<uint8_t>(std::max(0, fake::close_shows.load())));
    out.score.assign(out.surface.size(), 255);
    if (close) fake::close_width = image.width();
    if (close && works) ++fake::closeups;
    return works;                          // what was written before it failed must not count
}

/// One lamp 30 m ahead of the place where the map was begun, and the ground under it.
struct SurroundingsMap::Impl { Time begin = 0, t = -1e18; bool any = false; std::shared_ptr<const Surroundings> state; };
SurroundingsMap::SurroundingsMap() : impl_(std::make_unique<Impl>()) {}
SurroundingsMap::~SurroundingsMap() = default;
void SurroundingsMap::reset() { *impl_ = Impl(); ++fake::map_resets; }
std::shared_ptr<const Surroundings> SurroundingsMap::current() const { return impl_->state; }
void SurroundingsMap::update(Time t, const Intrinsics&, const CameraPose&, const EgoMotion& ego, const LaneState& lanes,
                             const std::vector<Track>& tracks, const SceneLook& look) {
    if (t <= impl_->t) ++fake::map_disorder;
    if (!impl_->any) impl_->begin = t;
    impl_->any = true;
    impl_->t = t;
    ++fake::map_updates;
    fake::map_looks += look.columns > 0;
    fake::map_lights += static_cast<int>(look.lights.size());
    fake::map_line = lanes.left.c0;
    fake::map_y = tracks.empty() ? 0 : tracks[0].y;
    auto s = std::make_shared<Surroundings>();
    s->t = t;
    s->axes = 1;
    s->u = static_cast<double>(ego.speed) * (t - impl_->begin);
    Thing lamp;
    lamp.id = 1;
    lamp.kind = ThingKind::STREET_LAMP;
    lamp.x = 30 - ego.speed * static_cast<float>(t - impl_->begin);
    lamp.y = 5;
    s->things.push_back(lamp);
    auto g = std::make_shared<GroundMap>();
    g->columns = g->rows = 1;
    g->surface.assign(1, 0);
    g->sure.assign(1, 255);
    s->ground = std::move(g);
    impl_->state = std::move(s);
}

void advance(Surroundings& s, float speed, float, float dt) {
    for (Thing& o : s.things) o.x -= speed * dt;
    s.t += static_cast<double>(dt);
}

/// Speed straight from GPS; not safe for several threads, like the real one.
struct MotionFilter::Impl { EgoMotion e; long samples = 0; bool steep = false; };
MotionFilter::MotionFilter() : impl_(std::make_unique<Impl>()) {}
MotionFilter::~MotionFilter() = default;
void MotionFilter::reset() { const bool steep = impl_->steep; *impl_ = Impl(); impl_->steep = steep; }
void MotionFilter::setOffRoad(bool on) { fake::steep += static_cast<int>(on) - static_cast<int>(impl_->steep); impl_->steep = on; }
uint32_t MotionFilter::mountTurns() const { return static_cast<uint32_t>(fake::mount_turns.load()); }
bool MotionFilter::mountTurn(uint32_t after, MountTurn& out) const {
    if (after >= mountTurns()) return false;
    out = MountTurn();
    out.serial = after + 1;
    out.t = impl_->e.t;
    out.kind = static_cast<MountTurn::Kind>(fake::mount_kind.load());
    out.pitch = fake::mount_pitch;
    return true;
}
void MotionFilter::pushImu(Time t, const Vec3& a, const Vec3& g) { impl_->e.t = t; impl_->e.accel = a.x; impl_->e.yaw_rate = g.z; ++impl_->samples; }
void MotionFilter::pushGps(const GpsFix& f) { impl_->e.speed = f.speed; impl_->e.speed_sigma = 0.2f; impl_->e.gps_ok = true; impl_->e.lat = f.lat; impl_->e.lon = f.lon; }
void MotionFilter::pushPressure(Time, float) {}
EgoMotion MotionFilter::at(Time t) const { EgoMotion e = impl_->e; e.t = t; return e; }
bool MotionFilter::mountAngles(float&, float&) const { return impl_->samples > 0; }

} // namespace miles

#endif
