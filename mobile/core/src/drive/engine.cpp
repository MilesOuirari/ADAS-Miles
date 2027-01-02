#include "miles/engine.hpp"
#include "miles/detector.hpp"
#include "miles/log.hpp"
#include "miles/offroad.hpp"
#include "miles/picture.hpp"
#include "miles/road.hpp"
#include "miles/signs.hpp"
#include "braking.hpp"
#include "eye_motion.hpp"
#include "mount_gravity.hpp"
#include "recorder.hpp"
#include "scene_worker.hpp"
#include "state_math.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <deque>
#include <mutex>
#include <optional>

namespace miles {
namespace {

constexpr int   kLongSide   = 1280;       ///< Pictures are reduced to about this size [px]
constexpr float kStale      = 1.0f;       ///< Older results of the camera are not shown [s]
constexpr float kReliableTo = 0.6f;       ///< Distances last measured longer ago are not reliable [s]
constexpr float kLimitStale = 5.0f;       ///< A limit may have changed when the camera was off this long [s]
constexpr double kSlow       = 0.12;       ///< Pictures further apart than this are hard to follow for the calibration [s]
constexpr float  kAlarming   = 1.5f;       ///< Braking that would be needed from which a vehicle is looked at again, half of what a warning takes [m/s²]
constexpr float  kAlarmingClosing = 1.5f;  ///< Slower approaches never warn [m/s]
constexpr double kLookSlow   = 0.25;       ///< When results take this long the processor is busy: the street around waits longer [s]
constexpr double kLookRarely = 1.0;        ///< Between two looks at the street then, and while the car stands [s]
constexpr double kAroundStale = 2.5;       ///< The map of the street is not shown any more [s]
constexpr double kSensorsLost = 3.0;      ///< Without any sensor for this long the own movement is unknown [s]
constexpr size_t kMaxWaiting = 12000;     ///< Sensor samples while no picture comes: about a minute
constexpr double kInHand     = 60;        ///< Somebody who takes the phone out of its holder puts it back within this time [s]

/// How much work is done per tier.
struct Effort {
    double interval;                      ///< Least time between two analysed pictures [s]
    int    signs_every;                   ///< Signs in every n-th of them
    float  crop_from;                     ///< Own speed from which the road far ahead gets a second look, negative = never [m/s]
    double scene;                         ///< Least time between two looks at the street around, negative = never [s]
};
constexpr Effort kEfforts[3] = {{0.19, 2, -1, -1}, {0.045, 2, 8, 0.33}, {0, 1, 0, 0.2}};

/// Clock of camera and sensors on Android; also runs while the phone sleeps.
double clockNow() {
    timespec t{};
    clock_gettime(CLOCK_BOOTTIME, &t);
    return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
}

bool speedKnown(const EgoMotion& e) { return std::isfinite(e.speed_sigma) && std::isfinite(e.speed); }

/// Vehicles in our path that begin to become dangerous, the worst first.
std::vector<const Track*> alarming(const std::vector<Track>& tracks, const EgoMotion& ego) {
    std::vector<std::pair<float, const Track*>> all;
    for (const Track& o : tracks) {
        const float needed = o.in_path && o.vx < -kAlarmingClosing ? brakingNeeded(approach(o, ego), 1.0f) : 0;
        if (needed >= kAlarming) all.push_back({needed, &o});
    }
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<const Track*> out;
    for (const auto& a : all) out.push_back(a.second);
    return out;
}

/// Everything learned from one picture. Never changed once it is published.
struct Seen {
    Time       t = 0;
    EgoMotion  ego;
    CameraPose pose;
    Intrinsics cam;                       ///< Of the original picture
    float      lens_to_bumper = 0, lens_offset = 0;
    LaneState  lanes;
    std::vector<Track> tracks;            ///< Boxes in pixels of the original picture
    uint32_t   lead_id = 0;
    SpeedLimit limit;
    Visibility view;
    Performance perf;
};

using Sample = std::variant<InertialSample, GpsFix, PressureSample>;

void push(MotionFilter& f, const Sample& s) {
    if (const auto* i = std::get_if<InertialSample>(&s)) f.pushImu(i->t, i->accel, i->gyro);
    else if (const auto* g = std::get_if<GpsFix>(&s)) f.pushGps(*g);
    else if (const auto* p = std::get_if<PressureSample>(&s)) f.pushPressure(p->t, p->hpa);
}

} // namespace

/**
 * Locks: `vision` is held for a whole picture, so only start() may wait for it.
 * All others are held for microseconds, and nobody takes a second one of them
 * except evaluate(), which takes `sensors` or `result` while holding `reading`.
 */
struct Engine::Impl {
    // Belongs to the vision thread.
    std::mutex   vision;
    Detector     detector;
    SignReader   signs;
    std::string  detector_path, sign_path, facing_path;
    bool         detector_ok = false, signs_ok = false;
    LaneFinder   finder;
    Calibrator   calibrator;
    SightCheck   sight;
    Tracker      tracker;
    SecondLook   doubts;                  ///< At vehicles that begin to become dangerous
    float        lens_offset = 0;         ///< Right of the middle of the car [m]
    float        lens_to_bumper = VehicleShape().lens_to_bumper;
    MotionFilter own;                     ///< Same input as `motion`; so the analysis never blocks the display
    Image        image;
    Intrinsics   cam;                     ///< Of the last picture
    Time         last_picture = 0;
    Time         last_look = -1e18;       ///< Last picture in which the detector looked
    double       look_gap = 0;            ///< Time until the next picture came after that
    bool         has_picture = false;
    long         analysed = 0;            ///< Pictures in which the detector looked
    SpeedLimit   limit;
    std::deque<Time> recent;              ///< Analysed pictures of the last two seconds
    float        latency = 0;
    std::function<void(const TrackerInput&)> watcher;
    bool         looks_around = false, step_by_step = false;

    // Wishes that the vision thread fulfils before the next picture.
    std::mutex   wishes;
    std::optional<VehicleShape> wish_car;
    std::optional<CameraPose>   wish_pose;
    bool         wish_recalibrate = false;
    std::optional<std::shared_ptr<EyeMotion>> wish_eye;
    std::optional<bool> wish_rough;

    std::shared_ptr<EyeMotion> eye;       ///< Of the vision thread: own movement from the camera alone, if that is wanted
    float        known_height = 0;        ///< Of the lens, measured with the help of the sensors; 0 = not yet [m]
    const MotionFilter nothing;           ///< What the sensors say then
    std::mutex   eyes;
    std::shared_ptr<EyeMotion> shown_eye; ///< The same for everybody else
    std::mutex   opening;                 ///< Only one of the modes opens or ends at a time

    std::mutex   sensors;
    MotionFilter motion;
    std::shared_ptr<OffRoad> rough;       ///< The off-road mode; null = off. Copied under the lock, used outside of it
    uint32_t     turns = 0;               ///< Of the phone in its holder that were looked at
    Time         held = -1e18;            ///< Somebody had the phone in his hand
    MountGravity gravity;                 ///< Only while the off-road mode is on
    std::vector<MountTurn> doubted;       ///< Turns that gravity still has to confirm
    std::vector<Sample> waiting;          ///< For `own`
    Time         last_sample = -1e18;

    std::mutex   result;
    std::shared_ptr<const Seen> seen;

    std::mutex   reading;
    Warner       warner;
    LiveState    unread;                  ///< For evaluate() when nobody reads
    Time         last_recorded = -1e18;
    std::atomic<Time> last_state{-1e18};  ///< Time of the newest state given out
    std::atomic<Time> last_reader{-1e18};

    std::atomic<bool> started{false}, configured{false};
    std::atomic<int>  tier{1};
    std::atomic<int>  street{2};          ///< The scene network works as in the lower one of both tiers
    std::atomic<bool> surroundings{true};
    std::atomic<bool> turned{false};      ///< The off-road mode still has to forget how the phone sat
    Recorder     recorder;
    SceneWorker  scene;                   ///< The street around, on its own thread

    void setCar(const VehicleShape& car) { tracker.setOwnCar(car); lens_offset = car.lens_offset; lens_to_bumper = car.lens_to_bumper; }
    void fulfil();
    void forgetScene();
    void add(const Sample& s, Time t);
    EgoMotion movement(Time t) const { return eye ? eye->at(t) : own.at(t); }
    void useEye(std::shared_ptr<EyeMotion> e);
    void wishEye(std::shared_ptr<EyeMotion> e);
    std::shared_ptr<OffRoad> offRoad() { const std::lock_guard<std::mutex> lock(sensors); return rough; }
    void endOffRoad(bool keep_way);
    bool phoneTurned(const Sample& s, Time t);
    void forgetMounting();
    bool learning(Time t);
    bool detectorRests(Time t);
    void analyse(const Picture& p, double entered, bool rests, OffRoad* ground);
    void lookAround(SceneWorker::Moment moment);
    void publish(std::shared_ptr<const Seen> s) { const std::lock_guard<std::mutex> lock(result); seen.swap(s); }
    std::shared_ptr<const Seen> latest() { const std::lock_guard<std::mutex> lock(result); return seen; }
    bool hasData();
    void compose(Time t, LiveState& out);
    bool evaluate(Time t, LiveState& out);
    void keepRecording(Time t);
};

// ---- vision thread

void Engine::Impl::fulfil() {
    std::optional<VehicleShape> car;
    std::optional<CameraPose>   pose;
    std::optional<std::shared_ptr<EyeMotion>> other;
    std::optional<bool> steep;
    bool again;
    {
        const std::lock_guard<std::mutex> lock(wishes);
        car.swap(wish_car);
        pose.swap(wish_pose);
        other.swap(wish_eye);
        steep.swap(wish_rough);
        again = wish_recalibrate;
        wish_recalibrate = false;
    }
    if (car) setCar(*car);
    if (steep) own.setOffRoad(*steep);
    if (other) useEye(std::move(*other));
    if (again) { calibrator.reset(); forgetScene(); known_height = 0; }
    if (pose) { calibrator.restore(*pose); known_height = pose->valid ? pose->height : 0; }
}

/// What was seen so far was measured with another movement. The position of the camera is checked again and mostly stays.
void Engine::Impl::useEye(std::shared_ptr<EyeMotion> e) {
    const CameraPose pose = calibrator.pose();
    if (!eye && pose.valid) known_height = pose.height;
    eye = std::move(e);
    calibrator.reset();
    forgetScene();
    if (pose.valid) calibrator.restore(pose);
}

/// Nothing in sight has to do with what was there before.
void Engine::Impl::forgetScene() {
    finder.reset();
    tracker.reset();
    doubts.reset();
    sight.reset();
    scene.clear();
}

void Engine::picture(const Picture& p) {
    Impl& e = *impl_;
    const double entered = clockNow();
    const std::lock_guard<std::mutex> hold(e.vision);
    if (!e.started || !std::isfinite(p.t) || !(p.cam.fx > 0) || !(p.cam.fy > 0)) return;
    if (e.has_picture && p.t < e.last_picture - 5) {       // the last time was wrong, or the clock was set back
        e.forgetScene();
        e.has_picture = false;
    }
    // Needs more pictures than the analysis, and gets them before the networks take their time.
    const std::shared_ptr<OffRoad> rough = e.offRoad();
    if (rough) rough->offer(p, p.exposure, p.readout);
    // The first condition also drops repeated pictures. 5 ms: camera times are not exact.
    const double interval = e.learning(p.t) ? 0.045 : kEfforts[e.tier].interval;
    if (e.has_picture && (p.t <= e.last_picture || p.t < e.last_picture + interval - 0.005)) return;
    const bool rests = e.detectorRests(p.t);
    if (!convert(p, kLongSide, e.image, !rests)) { logError("picture: description makes no sense"); return; }
    e.analyse(p, entered, rests, rough.get());
    e.keepRecording(p.t);
}

/// The camera does not know its position yet and can find it out now.
bool Engine::Impl::learning(Time t) {
    if (calibrator.pose().valid) return false;
    const EgoMotion ego = movement(t);
    return speedKnown(ego) && ego.speed > 4;
}

/**
 * The calibration follows the texture of the road from picture to picture, which
 * fails on motorways when a slow phone manages only five of them per second.
 * Nobody can be warned before it is done, so until then detector and signs step back.
 */
bool Engine::Impl::detectorRests(Time t) {
    if (last_picture == last_look) look_gap = t - last_look;
    const double pause = look_gap > kSlow ? std::min(3 * look_gap, 0.6) : kEfforts[tier].interval;
    return t < last_look + pause - 0.005 && t > last_look && learning(t);
}

void Engine::Impl::analyse(const Picture& p, double entered, bool rests, OffRoad* ground) {
    const double begin = clockNow();
    fulfil();
    std::vector<Sample> samples;
    {
        const std::lock_guard<std::mutex> lock(sensors);
        samples.swap(waiting);
    }
    for (const Sample& s : samples) push(own, s);
    // Another camera or orientation: the old pose means nothing for it.
    if (cam.width > 0 && (cam.width != image.cam.width || cam.height != image.cam.height || std::fabs(cam.fx / image.cam.fx - 1) > 0.05f)) {
        calibrator.reset();
        forgetScene();
        turned = true;
        forgetMounting();
    }
    cam = image.cam;
    if (has_picture && p.t > last_picture + static_cast<double>(kLimitStale)) limit = SpeedLimit();
    last_picture = p.t;
    if (!rests) last_look = p.t;
    has_picture = true;

    const Effort& effort = kEfforts[tier];
    if (eye) eye->offer(p, calibrator.pose(), known_height, step_by_step);
    const EgoMotion ego = movement(p.t);
    auto s = std::make_shared<Seen>();
    s->t = p.t;
    s->ego = ego;
    s->cam = p.cam;
    s->lens_to_bumper = lens_to_bumper;
    s->lens_offset = lens_offset;
    sight.setPose(calibrator.pose());
    s->view = sight.update(image, ego);
    s->lanes = finder.update(image, calibrator.pose(), ego);
    if (eye) {
        Heading h;
        Calibrator::Direction d;
        if (eye->heading(h)) d = {h.pitch, h.yaw}; else d.pitch = kInf;
        calibrator.update(image, finder, s->lanes, ego, nothing, &d);
    } else {
        calibrator.update(image, finder, s->lanes, ego, own);
    }
    s->pose = calibrator.pose();

    std::vector<Detection> detections;
    if (detector_ok && !rests) {
        const float speed = speedKnown(ego) ? std::max(0.0f, ego.speed) : kInf;
        const bool  crop = effort.crop_from >= 0 && speed >= effort.crop_from;
        detections = detector.run(image, crop ? Detector::roadCrop(image.cam, s->pose, s->lanes.curvature) : Box());
    }
    if (!rests && watcher) watcher({p.t, image.cam, s->pose, ego, s->lanes, detections});
    if (!rests) tracker.update(p.t, image.cam, s->pose, ego, s->lanes, detections);
    s->tracks = tracker.tracks(p.t);
    // Whoever begins to become dangerous is looked at again. Without a position nobody is warned anyway.
    const int network = scene.width(p.t);           // before the answers: if it is free, its last one is among them
    for (const SceneWorker::Answer& a : scene.answers()) doubts.answer(a.of.track, a.of.t, a.of.box, a.look);
    Closeup closeup;
    if (!rests) doubts.remember(image, s->tracks);
    if (!rests && s->pose.valid) closeup = doubts.examine(image, alarming(s->tracks, ego), lens_to_bumper, network);
    doubts.judge(p.t, s->tracks);
    std::optional<SceneWorker::Moment> moment;
    if (looks_around && surroundings && !rests && s->pose.valid) {
        moment = SceneWorker::Moment{p.t, image.cam, s->pose, ego, s->lanes, s->tracks, detector.lights(), lens_offset};
        for (Track& o : moment->tracks) o.y -= lens_offset;
    }
    // Up to here the lines were as the lens sees them; road users already belong to the middle of the car.
    for (LaneLine* l : {&s->lanes.left, &s->lanes.right, &s->lanes.left2, &s->lanes.right2}) l->c0 += lens_offset;
    s->lead_id = tracker.leadId();
    if (signs_ok && !rests && analysed % effort.signs_every == 0) limit = signs.update(image, ego, s->pose);
    if (!rests) ++analysed;
    s->limit = limit;

    const float k = p.cam.fx / image.cam.fx;
    for (Track& o : s->tracks)
        for (float* v : {&o.box.x0, &o.box.y0, &o.box.x1, &o.box.y1}) *v = (*v + 0.5f) * k - 0.5f;

    recent.push_back(p.t);
    while (recent.size() > 2 && recent.front() < p.t - 2) recent.pop_front();
    if (recent.size() > 1 && recent.back() > recent.front())
        s->perf.vision_fps = static_cast<float>(static_cast<double>(recent.size() - 1) / (recent.back() - recent.front()));
    // Recorded drives have their own clock; then only the analysis counts, and step by step not even that.
    const double end = clockNow(), delay = entered - p.t;
    const float  ms = static_cast<float>(1000 * (delay >= 0 && delay < 1 ? end - p.t : end - begin));
    if (!rests && !step_by_step) latency = latency <= 0 ? ms : latency + 0.2f * (ms - latency);
    // Without the detector we are blind for road users, however clear the picture is. The same if its network
    // fails, or if the phone is so slow that no distance is reliable by the time it is known.
    if (!detector_ok || !detector.sees() || latency > 1000 * kReliableTo) s->view = {Sight::BLIND, SightReason::NONE};
    s->perf.latency_ms = latency;
    s->perf.tier = tier;
    publish(std::move(s));
    if (closeup.track && scene.ask(std::move(closeup)) && step_by_step) scene.settle();
    const CameraPose mounted = calibrator.pose();
    if (ground) ground->setYaw(mounted.valid ? mounted.yaw : 0);        // else a lean along would show as one to the side
    // Before the street around takes the picture away. Without the detector it has no colours.
    if (ground && !rests && ground->wantsImage(p.t)) {
        ground->look(image, mounted.valid ? RoadView{image.cam, mounted, ego.pitch_offset}.horizon(image.cam.cx) : 0.5f * static_cast<float>(image.height()));
    }
    if (moment) lookAround(std::move(*moment));
}

/// The warnings for this picture are out. Now the street around may have it, as often as the phone can afford.
void Engine::Impl::lookAround(SceneWorker::Moment moment) {
    const double interval = kEfforts[std::min<int>(tier, street)].scene;
    const bool   stands = speedKnown(moment.ego) && moment.ego.speed < 0.5f, busy = latency > 1000 * kLookSlow;
    const bool   picture = interval >= 0 && scene.wantsPicture(moment.t, stands || busy ? std::max(interval, kLookRarely) : interval);
    scene.add(std::move(moment), picture ? &image : nullptr);
    if (step_by_step) scene.settle();
}

// ---- sensors

void Engine::Impl::add(const Sample& s, Time t) {
    if (!std::isfinite(t)) return;
    {
        const std::lock_guard<std::mutex> lock(sensors);
        push(motion, s);
        if (rough && phoneTurned(s, t)) turned = true;
        last_sample = std::max(last_sample, t);
        // While the camera is off the oldest samples are the least useful.
        if (waiting.size() >= kMaxWaiting) waiting.erase(waiting.begin(), waiting.begin() + kMaxWaiting / 4);
        waiting.push_back(s);
    }
    std::visit([this](const auto& v) { recorder.add(v); }, s);
    if (turned) forgetMounting();
}

/// The phone sits differently now, and that is certain: what bad ground alone can look like does not count. The caller holds `sensors`.
bool Engine::Impl::phoneTurned(const Sample& s, Time t) {
    if (const auto* felt = std::get_if<InertialSample>(&s)) gravity.add(felt->t, felt->accel);
    bool found = false;
    for (MountTurn m; motion.mountTurn(turns, m); turns = m.serial) {
        const bool in_hand = std::fabs(m.t - held) < kInHand;
        if (m.kind == MountTurn::Kind::HELD) held = m.t;
        if (m.kind == MountTurn::Kind::TURNED && !in_hand && MountGravity::canTell(m)) doubted.push_back(m);
        else found = found || m.kind == MountTurn::Kind::TURNED || (m.kind == MountTurn::Kind::LOST && in_hand);
    }
    for (size_t i = 0; i < doubted.size();) {
        if (t < MountGravity::ready(doubted[i])) { ++i; continue; }
        found = found || gravity.confirms(doubted[i]);
        doubted.erase(doubted.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return found;
}

/// The zero of the tilt meter is worth nothing any more. Never waits: while a mode opens or ends, the next sample tries again.
void Engine::Impl::forgetMounting() {
    const std::unique_lock<std::mutex> one(opening, std::try_to_lock);
    if (!one || !turned.exchange(false)) return;
    const std::shared_ptr<OffRoad> mode = offRoad();
    if (!mode) return;
    SlamSetup setup = mode->setup();
    setup.lens_height = 0;
    setup.lens_height_sigma = kInf;
    mode->reset(setup);
}

void Engine::imu(Time t, const Vec3& accel, const Vec3& gyro) {
    impl_->add(InertialSample{t, accel, gyro}, t);
    impl_->keepRecording(t);
}
void Engine::gps(const GpsFix& fix) {
    impl_->add(fix, fix.t);
    if (const std::shared_ptr<OffRoad> o = impl_->offRoad()) o->gps(fix);
}
void Engine::pressure(Time t, float hpa) {
    impl_->add(PressureSample{t, hpa}, t);
    if (const std::shared_ptr<OffRoad> o = impl_->offRoad()) o->pressure(t, hpa);
}
void Engine::accel(Time t, const Vec3& force) { if (const std::shared_ptr<OffRoad> o = impl_->offRoad()) o->accel(t, force); }
void Engine::gyro(Time t, const Vec3& rate) { if (const std::shared_ptr<OffRoad> o = impl_->offRoad()) o->gyro(t, rate); }

// ---- display

bool Engine::Impl::hasData() {
    {
        const std::lock_guard<std::mutex> lock(sensors);
        if (last_sample > -1e17) return true;
    }
    return latest() != nullptr;
}

/// The latest results, moved on to the time `t`.
void Engine::Impl::compose(Time t, LiveState& out) {
    out.t = t;
    out.demo = false;
    {
        const std::lock_guard<std::mutex> lock(sensors);
        out.ego = motion.at(t);
        if (t > last_sample + kSensorsLost) {
            out.ego.speed_sigma = kInf;
            out.ego.gps_ok = out.ego.slope_valid = false;
        }
    }
    std::shared_ptr<EyeMotion> seeing;
    { const std::lock_guard<std::mutex> lock(eyes); seeing = shown_eye; }
    if (seeing) {
        EgoMotion seen = seeing->at(t);
        // Where the car is only matters for the map of the trip.
        seen.gps_ok = out.ego.gps_ok; seen.lat = out.ego.lat; seen.lon = out.ego.lon; seen.gps_accuracy = out.ego.gps_accuracy;
        seen.altitude = out.ego.altitude; seen.heading = out.ego.heading;
        out.ego = seen;
    }
    const std::shared_ptr<const Seen> s = latest();
    const float age = s ? static_cast<float>(std::clamp(t - s->t, -0.2, 1e6)) : kInf;
    const float speed = speedKnown(out.ego) ? out.ego.speed : 0;
    out.lead_id = 0;
    out.headway = kInf;
    out.alert = Alert();
    out.pose = s ? s->pose : CameraPose();
    out.cam = s ? s->cam : Intrinsics();
    if (s) { out.lens_to_bumper = s->lens_to_bumper; out.lens_offset = s->lens_offset; }
    out.around.reset();
    out.perf = s ? s->perf : Performance();
    out.perf.tier = tier;
    out.perf.age = age;
    out.limit = age < kLimitStale ? s->limit : SpeedLimit();
    if (out.limit.kmh != 0) out.limit.distance += speed * age;
    if (!(age < kStale)) {                // no picture for a while: say so, show nothing old
        out.view = {Sight::BLIND, SightReason::NONE};
        out.lanes = LaneState();
        out.tracks.clear();
        out.perf.vision_fps = 0;
        return;
    }
    out.view = s->view;
    // With its own time: whoever shows it moves it on.
    if (surroundings) out.around = scene.current();
    if (out.around && !(std::fabs(t - out.around->t) < kAroundStale)) out.around.reset();
    out.lanes = s->lanes;
    advance(out.lanes, speed, std::isfinite(out.ego.yaw_rate) ? out.ego.yaw_rate : 0, age);
    out.tracks = s->tracks;
    // Our driver may have braked since the picture was taken. The camera does not know it yet.
    const bool felt = speedKnown(out.ego) && speedKnown(s->ego) && std::isfinite(out.ego.accel + s->ego.accel);
    for (Track& o : out.tracks) {
        if (felt) advance(o, age, s->ego, out.ego); else advance(o, age);
        o.reliable = o.reliable && o.unseen < kReliableTo;
        o.ttc_reliable = o.ttc_reliable && o.unseen < kReliableTo;
        if (o.id == s->lead_id) out.lead_id = o.id;
    }
    std::stable_sort(out.tracks.begin(), out.tracks.end(), [](const Track& a, const Track& b) { return a.x < b.x; });
    const Track* lead = out.lead();
    if (lead && speed > 1) out.headway = std::max(0.0f, lead->x) / speed;
}

/// The caller holds `reading`.
bool Engine::Impl::evaluate(Time t, LiveState& out) {
    // Two screens may ask slightly out of order: time never runs backwards for
    // them. A large step means that the clock itself was changed.
    const Time last = last_state;
    if (t < last && t > last - 1) t = last;
    if (!started || !hasData()) return false;
    last_state = t;
    compose(t, out);
    warner.update(out);
    // The trip file keeps ten states per second; every alert lasts longer than that.
    if (recorder.running() && (t >= last_recorded + 0.09 || t < last_recorded)) {
        last_recorded = t;
        recorder.add(out);
    }
    return true;
}

bool Engine::stateAt(Time t, LiveState& out) {
    if (!std::isfinite(t)) return false;
    const std::lock_guard<std::mutex> lock(impl_->reading);
    impl_->last_reader = t;
    return impl_->evaluate(t, out);
}

/// The trip goes on when no screen asks for states, for example behind another app.
void Engine::Impl::keepRecording(Time t) {
    if (!recorder.running() || t < last_reader + 0.3 || t < last_state + 0.1) return;
    const std::lock_guard<std::mutex> lock(reading);
    evaluate(t, unread);
}

// ---- control

Engine::Engine() : impl_(std::make_unique<Impl>()) {}
Engine::~Engine() = default;

bool Engine::start(const EngineConfig& config) {
    Impl& e = *impl_;
    { const std::lock_guard<std::mutex> one(e.opening); e.endOffRoad(true); }
    const std::lock_guard<std::mutex> hold(e.vision);
    const int threads = std::clamp(config.threads, 1, 8);
    if (!e.detector_ok || config.detector_model != e.detector_path) {
        e.detector_ok = !config.detector_model.empty() && e.detector.load(config.detector_model, threads);
        e.detector_path = config.detector_model;
        if (!e.detector_ok) logError("engine: no detector, road users stay unknown");
    }
    if (config.facing_model != e.facing_path) {
        if (!e.detector.loadFacing(config.facing_model, threads, config.closer_looks) && !config.facing_model.empty())
            logError("engine: no closer look at road users");
        e.facing_path = config.facing_model;
    }
    e.step_by_step = config.step_by_step;
    e.looks_around = !config.scene_model.empty() || e.detector.knowsLights();
    if (e.looks_around) e.scene.open(config.scene_model, config.scene_threads);
    if (!e.signs_ok || config.sign_model != e.sign_path) {
        e.signs_ok = !config.sign_model.empty() && e.signs.load(config.sign_model, threads);
        e.sign_path = config.sign_model;
    }
    if (!e.configured) {
        e.setCar(config.car);
        const std::lock_guard<std::mutex> lock(e.reading);
        e.warner.configure(config.warnings, config.car.width);
    }
    if (e.started) {                      // another trip with the same engine
        const CameraPose pose = e.calibrator.pose();
        e.calibrator.reset();
        if (pose.valid) e.calibrator.restore(pose);
        e.forgetScene();
        e.signs.reset();
        e.limit = SpeedLimit();
        e.own.reset();
        if (e.eye) e.eye->reset();
        e.recent.clear();
        e.has_picture = false;
        e.analysed = 0;
        e.latency = 0;
        e.last_look = -1e18;
        e.look_gap = 0;
        e.publish(nullptr);
        {
            const std::lock_guard<std::mutex> lock(e.sensors);
            e.motion.reset();
            e.waiting.clear();
            e.last_sample = -1e18;
        }
        const std::lock_guard<std::mutex> lock(e.reading);
        e.warner.reset();
        e.last_state = e.last_reader = -1e18;
    }
    e.started = true;
    return e.detector_ok && (e.signs_ok || config.sign_model.empty());
}

void Engine::configure(const VehicleShape& car, const WarningSettings& warnings) {
    impl_->configured = true;
    {
        const std::lock_guard<std::mutex> lock(impl_->wishes);
        impl_->wish_car = car;
    }
    const std::lock_guard<std::mutex> lock(impl_->reading);
    impl_->warner.configure(warnings, car.width);
}

void Engine::setTier(int tier, int street) {
    impl_->tier = std::clamp(tier, 0, 2);
    impl_->street = std::clamp(street, 0, 2);
    if (const std::shared_ptr<OffRoad> o = impl_->offRoad()) o->setTier(impl_->tier);
}

void Engine::setSurroundings(bool on) {
    if (impl_->surroundings.exchange(on) && !on) impl_->scene.clear();
}

bool Engine::setCameraOnly(const std::string& road_model, int threads) {
    Impl& e = *impl_;
    const std::lock_guard<std::mutex> one(e.opening);
    std::shared_ptr<EyeMotion> eye;
    {
        const std::lock_guard<std::mutex> lock(e.eyes);
        if (road_model.empty() == !e.shown_eye) return true;
    }
    if (!road_model.empty()) {
        eye = std::make_shared<EyeMotion>();
        if (!eye->open(road_model, std::clamp(threads, 1, 8))) { logError("engine: no road network, the sensors stay"); return false; }
    }
    if (eye) e.endOffRoad(true);
    e.wishEye(std::move(eye));
    return true;
}

void Engine::Impl::wishEye(std::shared_ptr<EyeMotion> e) {
    { const std::lock_guard<std::mutex> lock(wishes); wish_eye = e; }
    const std::lock_guard<std::mutex> lock(eyes);
    shown_eye = std::move(e);
}

bool Engine::setOffRoad(const OffRoadConfig* config, bool keep_way) {
    Impl& e = *impl_;
    const std::lock_guard<std::mutex> one(e.opening);
    e.endOffRoad(keep_way);
    if (!config) return true;
    e.turned = false;                                      // from here on, also while it opens
    const auto mode = std::make_shared<OffRoad>();
    if (!mode->start(*config)) { logError("engine: no off-road mode"); return false; }
    bool eye;
    { const std::lock_guard<std::mutex> lock(e.eyes); eye = e.shown_eye != nullptr; }
    if (eye) e.wishEye(nullptr);                           // it needs the sensors that the other mode does without
    { const std::lock_guard<std::mutex> lock(e.wishes); e.wish_rough = true; }
    {
        const std::lock_guard<std::mutex> lock(e.sensors);
        e.motion.setOffRoad(true);
        e.turns = e.motion.mountTurns();
        e.held = -1e18;
        e.gravity = {};
        e.doubted.clear();
        e.rough = mode;
    }
    for (int tier = -1; tier != e.tier;) { tier = e.tier; mode->setTier(tier); }       // may change in this moment
    return true;
}

/// The caller holds `opening`.
void Engine::Impl::endOffRoad(bool keep_way) {
    std::shared_ptr<OffRoad> mode;
    {
        const std::lock_guard<std::mutex> lock(sensors);
        if (!rough) return;
        mode.swap(rough);
        motion.setOffRoad(false);
    }
    { const std::lock_guard<std::mutex> lock(wishes); wish_rough = false; }
    mode->stop(keep_way);
}

std::shared_ptr<OffRoad> Engine::offRoad() const { return impl_->offRoad(); }

CameraPose Engine::pose() const {
    {
        const std::lock_guard<std::mutex> lock(impl_->wishes);
        if (impl_->wish_pose) return *impl_->wish_pose;
        if (impl_->wish_recalibrate) return CameraPose();
    }
    const std::shared_ptr<const Seen> s = impl_->latest();
    return s ? s->pose : CameraPose();
}

void Engine::restorePose(const CameraPose& p) {
    const std::lock_guard<std::mutex> lock(impl_->wishes);
    impl_->wish_pose = p;
}

void Engine::recalibrate() {
    {
        const std::lock_guard<std::mutex> lock(impl_->wishes);
        impl_->wish_recalibrate = true;
        impl_->wish_pose.reset();
    }
    impl_->turned = true;
    impl_->forgetMounting();
}

bool Engine::startTrip(const std::string& path, const std::string& info_json) { return impl_->recorder.start(path, info_json); }
bool Engine::stopTrip() { return impl_->recorder.stop(); }

void Engine::watch(std::function<void(const TrackerInput&)> watcher) {
    const std::lock_guard<std::mutex> hold(impl_->vision);
    impl_->watcher = std::move(watcher);
}

} // namespace miles
