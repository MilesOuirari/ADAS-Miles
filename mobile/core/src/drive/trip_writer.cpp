#include "miles/trip.hpp"
#include "trip_around.hpp"
#include "trip_file.hpp"
#include "trip_format.hpp"
#include <algorithm>
#include <cmath>
#include <deque>

namespace miles {
namespace {

constexpr int64_t kJitter = 10;                  ///< States may come this much early [ms]
constexpr int64_t kLatest = 0xF0000000;          ///< Times are stored in 32 bits
constexpr size_t  kMaxInfo = 256 * 1024;

/// Mean of the samples within equal time steps.
class Average {
public:
    explicit Average(int64_t step) : step_(step) {}
    bool waiting() const { return count_ > 0; }
    /// True if the sample at `ms` begins a new step while a result is waiting.
    bool due(int64_t ms) const { return waiting() && ms / step_ != bin_; }
    void add(int64_t ms, const Vec3& a, const Vec3& b) {
        bin_ = ms / step_;
        time_ += static_cast<double>(ms);
        const double v[6] = {a.x, a.y, a.z, b.x, b.y, b.z};
        for (int i = 0; i < 6; ++i) sum_[i] += v[i];
        ++count_;
    }
    /// Returns the time [s] and starts again.
    Time take(Vec3& a, Vec3& b) {
        const double k = 1.0 / count_;
        auto f = [&](int i) { return static_cast<float>(sum_[i] * k); };
        a = {f(0), f(1), f(2)};
        b = {f(3), f(4), f(5)};
        const Time t = time_ * k / 1000.0;
        *this = Average(step_);
        return t;
    }

private:
    int64_t step_, bin_ = 0;
    double  time_ = 0, sum_[6] = {};
    int     count_ = 0;
};

/// A traffic light shows another colour than in the shot before.
bool lightChanged(const Surroundings& before, const Surroundings& now) {
    for (const Thing& o : now.things) {
        if (o.kind != ThingKind::TRAFFIC_LIGHT) continue;
        for (const Thing& p : before.things) if (p.id == o.id && p.kind == o.kind && p.colour != o.colour) return true;
    }
    return false;
}

bool finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

} // namespace

struct TripWriter::Impl {
    ChunkFile file;
    bool      failed = false;
    bool      started = false;                   ///< The first state defines time 0
    Time      start = 0;
    int64_t   last_state = 0;
    AlertKind shown = AlertKind::NONE;
    uint32_t  serial = 0;
    TripBlock block;
    Average   imu{kImuStep}, pressure{kPressureStep};
    std::vector<AroundShot> shots;               ///< Of the street around, not yet written
    int64_t   last_shot = -1, last_ground = 0;
    Bytes     around;                            ///< Ready to be written
    struct Drive { int64_t ms; float speed, yaw_rate; };
    std::deque<Drive> driven;                    ///< Own movement of the last seconds

    bool usable(Time t, int64_t& ms) const {
        if (!file.isOpen() || !started || !std::isfinite(t)) return false;
        const Time since = t - start;
        if (since < 0 || since > static_cast<double>(kLatest) / 1000.0) return false;
        ms = toMs(since);
        return true;
    }
    void flush() {
        Bytes out;
        appendBlock(out, block);
        out.insert(out.end(), around.begin(), around.end());
        around.clear();
        // Later chunks may succeed again, for example when old trips were deleted.
        if (!out.empty() && !file.append(out)) failed = true;
        block.clear();
    }
    /// Writes the chunk when it is old enough, whatever kind of data arrives.
    void tick(int64_t ms) {
        if (!block.states.empty() && ms - toMs(block.states.front().t) >= kChunkSpan) flush();
    }
    /// `next` is the first shot of the following chunk, if that has the same axes.
    void storeShots(const AroundShot* next = nullptr) {
        if (shots.empty()) return;
        if (next) { shots.push_back(*next); shots.back().only_place = true; }
        const Bytes content = encodeAround(shots);
        if (content.size() <= kChunkMaxSize)
            appendChunk(around, CHUNK_AROUND, static_cast<uint32_t>(shots.front().ms), static_cast<uint32_t>(shots.back().ms), content);
        shots.clear();
    }
    /// The street around has its own time, a little before that of the state, and its own rhythm.
    void addAround(const LiveState& s, int64_t ms) {
        driven.push_back({ms, std::isfinite(s.ego.speed) ? s.ego.speed : 0, std::isfinite(s.ego.yaw_rate) ? s.ego.yaw_rate : 0});
        while (driven.size() > 2 && driven.front().ms < ms - 3000) driven.pop_front();
        const Surroundings* a = s.around.get();
        AroundShot shot;
        if (!a || a->axes == 0 || !usable(a->t, shot.ms) || shot.ms <= last_shot) return;
        const bool other = !shots.empty() && shots.back().around->axes != a->axes;
        if (last_shot >= 0 && !other && shot.ms < last_ground + kAroundStep - 3 * kJitter) {
            if (shots.empty() || shot.ms < last_shot + kAroundSoon || !lightChanged(*shots.back().around, *a)) return;
            shot.same_ground = true;
        }
        const auto after = std::find_if(driven.begin(), driven.end(), [&](const Drive& d) { return d.ms >= shot.ms; });
        const Drive& now = after != driven.end() ? *after : driven.back();
        shot.speed = now.speed;
        shot.yaw_rate = now.yaw_rate;
        shot.around = s.around;
        if (other || (!shots.empty() && shot.ms - shots.front().ms >= kAroundSpan) || shots.size() >= kMaxShots) {
            storeShots(other ? nullptr : &shot);
            shot.same_ground = false;
        }
        last_shot = shot.ms;
        if (!shot.same_ground) last_ground = shot.ms;
        shots.push_back(std::move(shot));
    }
    void storeImu() {
        TripBlock::Imu i;
        i.t = imu.take(i.accel, i.gyro);
        if (block.imu.size() < kMaxPerChunk) block.imu.push_back(i);
    }
    void storePressure() {
        Vec3 p, unused;
        const Time t = pressure.take(p, unused);
        if (block.pressure.size() < kMaxPerChunk) block.pressure.push_back({t, p.x});
    }
};

TripWriter::TripWriter() : impl_(std::make_unique<Impl>()) {}
TripWriter::~TripWriter() { close(); }

bool TripWriter::open(const std::string& path, const std::string& info_json) {
    if (impl_->file.isOpen() || info_json.size() > kMaxInfo) return false;
    impl_ = std::make_unique<Impl>();
    if (!impl_->file.create(path, false)) return false;
    Bytes out = tripHeader(0);
    appendChunk(out, CHUNK_INFO, 0, 0, Bytes(info_json.begin(), info_json.end()));
    impl_->failed = !impl_->file.append(out);
    if (impl_->failed) impl_->file.close();
    return !impl_->failed;
}

void TripWriter::state(const LiveState& s) {
    Impl& w = *impl_;
    if (!w.started && std::isfinite(s.t)) { w.started = true; w.start = s.t; w.last_state = -kStateStep; }
    int64_t ms = 0;
    if (!w.usable(s.t, ms)) return;
    w.tick(ms);

    // An alert may be shorter than the time between two stored states. A rising
    // level of the same alert is not a new moment.
    if (s.alert.kind != AlertKind::NONE && s.alert.serial != w.serial && s.alert.kind != w.shown)
        w.block.moments.push_back({ms, s.alert.kind});
    w.shown = s.alert.kind;
    w.serial = s.alert.serial;
    w.addAround(s, ms);

    if (ms - w.last_state < kStateStep - kJitter) return;
    w.last_state = ms;
    w.block.states.push_back(s);
    LiveState& stored = w.block.states.back();
    stored.t = static_cast<double>(ms) / 1000.0;
    stored.around.reset();
    stored.alert.since = s.alert.kind == AlertKind::NONE ? 0 : s.alert.since - w.start;
}

void TripWriter::gps(const GpsFix& fix) {
    int64_t ms = 0;
    if (!impl_->usable(fix.t, ms) || !std::isfinite(fix.lat) || !std::isfinite(fix.lon)) return;
    impl_->tick(ms);
    if (impl_->block.gps.size() >= kMaxPerChunk) return;
    impl_->block.gps.push_back(fix);
    impl_->block.gps.back().t = static_cast<double>(ms) / 1000.0;
}

void TripWriter::imu(Time t, const Vec3& accel, const Vec3& gyro) {
    int64_t ms = 0;
    if (!impl_->usable(t, ms) || !finite(accel) || !finite(gyro)) return;
    if (impl_->imu.due(ms)) impl_->storeImu();
    impl_->tick(ms);
    impl_->imu.add(ms, accel, gyro);
}

void TripWriter::pressure(Time t, float hpa) {
    int64_t ms = 0;
    if (!impl_->usable(t, ms) || !std::isfinite(hpa)) return;
    if (impl_->pressure.due(ms)) impl_->storePressure();
    impl_->tick(ms);
    impl_->pressure.add(ms, {hpa, 0, 0}, {});
}

bool TripWriter::close() {
    if (!impl_->file.isOpen()) return false;
    if (impl_->imu.waiting()) impl_->storeImu();
    if (impl_->pressure.waiting()) impl_->storePressure();
    impl_->storeShots();
    impl_->flush();
    impl_->file.close();
    return !impl_->failed;
}

bool TripWriter::failed() const { return impl_->failed; }

} // namespace miles
