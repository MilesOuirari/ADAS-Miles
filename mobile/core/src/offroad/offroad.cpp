/**
 * Joins tilt meter, SLAM, way back and ground.
 *
 *   sensors, GPS  ->  TiltMeter and Slam at once (both only store)  ->  queue  ->  thread "way": pose, tilt, WayMemory
 *   pictures      ->  Slam (thread of its own)
 *   look()        ->  GroundWatch (thread of its own)
 *
 * The way is worked on ten times per second of SENSOR time, so a recorded drive gives the same result at any speed.
 */
#include "miles/offroad.hpp"
#include "offroad/climb.hpp"
#include "offroad/ground_watch.hpp"
#include "offroad/vec.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace miles {

using namespace offroad;

namespace {

constexpr double kBeat = 0.1;                       ///< Between two looks at the way [s]
constexpr double kMissing = 0.5;                    ///< Without samples of a sensor for so long the next one gives the beat [s]
constexpr double kClockBack = 1;                    ///< A time so much older than the newest: the clock was set back [s]
constexpr size_t kMostWaiting = 256;                ///< Half a minute, if the disk hangs
constexpr double kFresh = 3;                        ///< The speed of a fix counts for so long [s]

struct Event {
    Time     t = 0;
    SlamPose held;                                  ///< From the motion sensors at that time
    bool     is_fix = false;
    GpsFix   fix;
    int      rolling = 0;                           ///< As TiltMeter::rolling() at that time
    bool     only_save = false;
};

bool same(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

} // namespace

struct OffRoad::Impl {
    OffRoadConfig config;                           ///< slam and zero: under `mutex`
    std::atomic<bool> running{false}, trusted{true}, step_by_step{false};

    TiltMeter   tilt;
    Slam        slam;
    GroundWatch ground{slam};
    WayMemory   way;
    mutable std::mutex way_mutex;                   ///< Held for a few milliseconds at most: never while the disk works, and never together with `mutex`

    mutable std::mutex mutex;                       ///< For everything below
    std::condition_variable wake;
    std::thread thread;
    std::deque<Event> events;
    bool  ending = false;
    bool  any = false;
    Time  newest = 0, beat_at = -1e18, gyro_at = -1e18;
    Time  shown_picture = -1e18, done_picture = -1e18;              ///< step_by_step: last picture, and the last one SLAM has surely finished
    Climb climb;
    GpsFix last_fix;
    bool  fixed = false;

    ~Impl() { halt(); }

    void halt() {
        { const std::lock_guard<std::mutex> lock(mutex); ending = true; }
        wake.notify_all();
        if (thread.joinable()) thread.join();
    }

    /// The pose that place, tilt and way back may use. Where SLAM knows nothing, the motion sensors still know how the phone turned.
    SlamPose use(Time t, const SlamPose& held) const {
        SlamPose p = slam.at(t);
        if (trusted && placed(p)) return p;
        const SlamState state = trusted ? p.state : SlamState::OFF;
        p = held;
        p.state = state;
        return p;
    }

    SlamSetup learned() const {
        SlamSetup given;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            given = config.slam;
        }
        SlamSetup s = slam.learned();
        s.step_by_step = given.step_by_step;
        if (same(s.gyro_offset, given.gyro_offset)) s.gyro_offset = tilt.offset();      // SLAM did not run: standing was enough to learn it
        return s;
    }

    void work(const Event& e) {
        if (!e.only_save) pass(e);
        way.save();                                 // without the lock: a slow disk holds up this thread and nobody else
    }
    void pass(const Event& e) {
        const SlamPose pose = use(e.t, e.held);
        float up = NAN;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (climb.known()) up = static_cast<float>(climb.up());
        }
        if (!e.is_fix && trusted) tilt.slam(pose);
        const Tilt lean = tilt.at(e.t);
        int rolling;
        bool anew;
        {
            const std::lock_guard<std::mutex> lock(way_mutex);
            way.setRolling(e.rolling);
            way.setClimbed(up);
            if (e.is_fix) way.gps(e.fix, pose);
            else {
                if (std::isfinite(lean.sigma)) way.setLean(lean.side, lean.nose);
                way.add(pose);
            }
            rolling = way.rolling();
            anew = way.beganAnew();
        }
        if (e.is_fix && e.rolling == 0 && rolling != 0) tilt.setRolling(rolling);
        if (anew) { const std::lock_guard<std::mutex> lock(mutex); climb.restart(); }
        if (!e.is_fix && pose.state == SlamState::TRACKING) ground.drove(pose, tilt.shaking());
    }
    void run() {
        for (;;) {
            Event e;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this] { return ending || !events.empty(); });
                if (events.empty()) return;         // what is already there is still written down
                e = events.front();
                events.pop_front();
            }
            work(e);
        }
    }
    /// Without a thread: everything up to the last picture that SLAM has finished; all if there are no pictures.
    void settle() {
        for (;;) {
            Event e;
            {
                const std::lock_guard<std::mutex> lock(mutex);
                if (events.empty()) return;
                const bool pictures = newest - shown_picture < kMissing && newest > shown_picture - kClockBack;
                if (pictures && events.front().t > done_picture && events.size() < kMostWaiting) return;
                e = events.front();
                events.pop_front();
            }
            work(e);
        }
    }
    void put(Event e) {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (events.size() >= kMostWaiting) events.pop_front();
            events.push_back(e);
        }
        if (step_by_step) settle(); else wake.notify_one();
    }

    /// After every sample: is it time to look at the way again?
    void beat(Time t, bool gyro, bool sensor) {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (gyro) gyro_at = t;
            if (!any || t > newest || t < newest - kClockBack) newest = t;
            any = true;
            if (t < beat_at - kClockBack) beat_at = gyro_at = -1e18;
            if (t < beat_at + (sensor ? kBeat - 1e-4 : kMissing)) return;
            if (sensor && !gyro && t - gyro_at < kMissing && gyro_at > -1e17) return;
            beat_at = t;
        }
        Event e;
        e.t = t;
        e.held = tilt.held(t);
        e.rolling = tilt.rolling();
        put(e);
    }
};

OffRoad::OffRoad() : impl_(new Impl) {}
OffRoad::~OffRoad() { stop(true); }

bool OffRoad::start(const OffRoadConfig& c) {
    Impl& m = *impl_;
    stop(true);
    {
        const std::lock_guard<std::mutex> lock(m.mutex);
        m.config = c;
        m.events.clear();
        m.ending = m.any = m.fixed = false;
        m.beat_at = m.gyro_at = m.shown_picture = m.done_picture = -1e18;
    }
    m.trusted = c.trust_slam;
    m.step_by_step = c.slam.step_by_step;
    m.tilt.reset();
    m.tilt.setZero(c.zero);
    m.tilt.setOffset(c.slam.gyro_offset);
    double climbed;
    {
        const std::lock_guard<std::mutex> lock(m.way_mutex);
        m.way.open(c.way_file, c.same_drive);       // if it cannot be written, the way lives in memory
        climbed = static_cast<double>(m.way.climbed());
    }
    {
        const std::lock_guard<std::mutex> lock(m.mutex);
        m.climb.restart(climbed);
    }
    m.slam.start(c.slam);
    m.ground.start(c.ground_model, c.threads, c.slam.step_by_step);
    m.running = true;
    if (!c.slam.step_by_step) m.thread = std::thread([&m] { m.run(); });
    return true;
}

void OffRoad::stop(bool keep_way) {
    Impl& m = *impl_;
    if (!m.running.exchange(false)) return;
    if (m.step_by_step) {                           // no picture comes any more that could be waited for
        { const std::lock_guard<std::mutex> lock(m.mutex); m.shown_picture = -1e18; }
        m.settle();
    }
    m.halt();
    m.ground.stop();
    const SlamSetup learned = m.learned();
    const TiltZero zero = m.tilt.zero();
    m.slam.stop();
    {
        const std::lock_guard<std::mutex> lock(m.mutex);
        m.config.slam = learned;
        m.config.zero = zero;
    }
    m.way.save();                                   // while nobody has to wait for it; what is left for close() is one record
    const std::lock_guard<std::mutex> lock(m.way_mutex);
    m.way.close(keep_way);
}

void OffRoad::reset(const SlamSetup& setup) {
    Impl& m = *impl_;
    SlamSetup s = setup;
    // The gyroscope is the same one, however the phone sits.
    if (m.running && same(s.gyro_offset, {})) s.gyro_offset = m.tilt.offset();
    {
        const std::lock_guard<std::mutex> lock(m.mutex);
        m.config.slam = s;
        m.config.zero = {};
    }
    if (!m.running) return;
    m.tilt.reset();
    m.tilt.setZero({});
    m.tilt.setOffset(s.gyro_offset);
    m.slam.reset(s);
    m.ground.clear();
    const std::lock_guard<std::mutex> lock(m.way_mutex);
    m.way.turned();
}

void OffRoad::accel(Time t, const Vec3& force) {
    Impl& m = *impl_;
    if (!m.running || !std::isfinite(t) || !finite(force)) return;
    m.tilt.accel(t, force);
    m.slam.accel(t, force);
    m.beat(t, false, true);
}

void OffRoad::gyro(Time t, const Vec3& rate) {
    Impl& m = *impl_;
    if (!m.running || !std::isfinite(t) || !finite(rate)) return;
    m.tilt.gyro(t, rate);
    m.slam.gyro(t, rate);
    m.beat(t, true, true);
}

void OffRoad::gps(const GpsFix& fix) {
    Impl& m = *impl_;
    if (!m.running || !usable(fix)) return;
    m.tilt.gps(fix);
    m.slam.gps(fix);
    {
        const std::lock_guard<std::mutex> lock(m.mutex);
        m.last_fix = fix;
        m.fixed = true;
        m.climb.gps(fix);
    }
    Event e;
    e.t = fix.t;
    e.is_fix = true;
    e.fix = fix;
    e.held = m.tilt.held(fix.t);
    e.rolling = m.tilt.rolling();
    m.put(e);
    m.beat(fix.t, false, false);
}

void OffRoad::pressure(Time t, float hpa) {
    Impl& m = *impl_;
    if (!m.running) return;
    const std::lock_guard<std::mutex> lock(m.mutex);
    m.climb.pressure(t, static_cast<double>(hpa));
}

bool OffRoad::offer(const Picture& picture, float exposure, float readout) {
    Impl& m = *impl_;
    if (!m.running) return false;
    const bool taken = m.slam.offer(picture, exposure, readout);
    if (taken && m.step_by_step) {
        {
            const std::lock_guard<std::mutex> lock(m.mutex);
            m.done_picture = m.shown_picture;       // SLAM has waited for the picture before
            m.shown_picture = picture.t;
        }
        m.settle();
        m.ground.settle();
    }
    return taken;
}

bool OffRoad::wantsImage(Time t) const { return impl_->running && impl_->ground.wants(t); }
void OffRoad::look(const Image& image, float horizon) { if (impl_->running) impl_->ground.look(image, horizon); }
void OffRoad::setTier(int tier) { impl_->slam.setTier(tier); impl_->ground.setTier(tier); }
void OffRoad::setYaw(float yaw) { if (impl_->running) impl_->tilt.setYaw(yaw); }
bool OffRoad::zeroNow(Time t) { return impl_->running && impl_->tilt.zeroNow(t); }

void OffRoad::goBack(bool on) {
    const std::lock_guard<std::mutex> lock(impl_->way_mutex);
    impl_->way.goBack(on);
}

void OffRoad::newWay() {
    Impl& m = *impl_;
    {
        const std::lock_guard<std::mutex> lock(m.way_mutex);
        m.way.newWay();
    }
    {
        const std::lock_guard<std::mutex> lock(m.mutex);
        m.climb.restart();
    }
    if (!m.running) return;
    Event e;                                        // the file is emptied by the thread that may wait for the disk
    e.only_save = true;
    e.t = -1e18;
    m.put(e);
}

bool OffRoad::at(Time t, OffRoadState& out) const {
    const Impl& m = *impl_;
    if (!m.running || !std::isfinite(t)) return false;
    out = OffRoadState();
    out.t = t;
    GpsFix fix;
    bool fixed;
    {
        const std::lock_guard<std::mutex> lock(m.mutex);
        if (!m.any) return false;
        out.climbed_known = m.climb.known();
        if (out.climbed_known) out.climbed = static_cast<float>(m.climb.up());
        fix = m.last_fix;
        fixed = m.fixed && std::fabs(t - fix.t) < kFresh && fix.has_speed;
    }
    out.tilt = m.tilt.at(t);
    out.standing = m.tilt.standing();
    out.pose = m.slam.at(t);
    out.slam_trusted = m.trusted;
    const SlamPose pose = m.use(t, m.tilt.held(t));
    {
        const std::lock_guard<std::mutex> lock(m.way_mutex);
        out.way = impl_->way.guide(pose);
        out.place = m.way.onMap(pose);
        out.recorded = m.way.length();
        out.going_back = m.way.goingBack();
    }
    if (sized(pose) && std::isfinite(pose.speed_sigma)) {
        out.speed = static_cast<float>(std::hypot(static_cast<double>(pose.speed[0]), static_cast<double>(pose.speed[1]), static_cast<double>(pose.speed[2])));
        out.speed_sigma = pose.speed_sigma;
    } else if (fixed) {
        out.speed = fix.speed;
        out.speed_sigma = std::isfinite(fix.speed_accuracy) && fix.speed_accuracy > 0 ? fix.speed_accuracy : 0.5f;
    }
    out.times = m.slam.times();
    out.ground_ready = m.ground.ready();
    out.ground_per_second = m.ground.perSecond(t);
    return true;
}

std::shared_ptr<const WayLine> OffRoad::line() const {
    const std::lock_guard<std::mutex> lock(impl_->way_mutex);
    return impl_->way.line();
}

std::shared_ptr<const TerrainSheet> OffRoad::terrain() const { return impl_->running ? impl_->ground.sheet() : nullptr; }

SlamSetup OffRoad::setup() const {
    if (impl_->running) return impl_->learned();
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->config.slam;
}

TiltZero OffRoad::zero() const {
    const Impl& m = *impl_;
    if (m.running) return m.tilt.zero();
    const std::lock_guard<std::mutex> lock(m.mutex);
    return m.config.zero;
}

} // namespace miles
