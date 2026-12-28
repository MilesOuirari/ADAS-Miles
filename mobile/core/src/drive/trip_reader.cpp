#include "miles/trip.hpp"
#include "miles/log.hpp"
#include "state_math.hpp"
#include "trip_around.hpp"
#include "trip_file.hpp"
#include "trip_format.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace miles {
namespace {

// Limits for damaged and hostile files; a drive of 24 hours stays far below.
constexpr size_t  kMaxChunks  = 300000;
constexpr size_t  kMaxMoments = 20000;
constexpr int64_t kMaxBytes   = int64_t{1} << 30;
constexpr double  kGap        = 1.0;             ///< Longer pauses between states are not filled [s]
constexpr double  kHold       = 0.3;
constexpr int64_t kLatest     = int64_t{1} << 40;

struct Entry {
    ChunkHead head;                              ///< Of the states
    int64_t   at = 0;                            ///< Position of their content
    ChunkHead sensors;                           ///< Same time span; size 0 = none
    int64_t   sensors_at = 0;
    ChunkHead facing;                            ///< The same
    int64_t   facing_at = 0;
};
/// Of the street around: a time span of its own.
struct AroundEntry { ChunkHead head; int64_t at = 0; };

/// Read access to a trip file: finds all good chunks, loads one at a time.
class TripFile {
public:
    TripFile() = default;
    ~TripFile() { if (file_) std::fclose(file_); }
    TripFile(const TripFile&) = delete;
    TripFile& operator=(const TripFile&) = delete;

    bool open(const std::string& path) {
        file_ = std::fopen(path.c_str(), "rb");
        uint8_t head[kTripHeaderSize];
        if (!file_ || std::fread(head, 1, sizeof head, file_) != sizeof head || !readTripHeader(head, flags)) return false;
        scan();
        return !entries.empty();
    }
    bool load(int64_t at, uint32_t size, Bytes& content) {
        content.resize(size);
        return fseeko(file_, static_cast<off_t>(at), SEEK_SET) == 0 && std::fread(content.data(), 1, size, file_) == size;
    }

    uint16_t                 flags = 0;
    std::string              info;
    std::vector<Entry>       entries;            ///< By time
    std::vector<AroundEntry> around;             ///< By time
    std::vector<TimedMoment> moments;

private:
    /// Checks every chunk once, up to the first bad one. Nothing is decoded yet.
    void scan() {
        int64_t   at = kTripHeaderSize;
        uint8_t   head[kChunkHeadSize];
        Bytes     content;
        ChunkHead sensors, facing;
        int64_t   sensors_at = 0, facing_at = 0;
        std::vector<TimedMoment> found;
        for (size_t n = 0; n < kMaxChunks && at < kMaxBytes; ++n) {
            if (std::fread(head, 1, sizeof head, file_) != sizeof head) return;
            const ChunkHead h = readChunkHead(head);
            if (h.size > kChunkMaxSize || h.end < h.begin) return;
            content.resize(h.size);
            if (std::fread(content.data(), 1, h.size, file_) != h.size || chunkCrc(head, content.data(), h.size) != h.crc) return;
            at += static_cast<int64_t>(kChunkHeadSize);
            if ((n == 0) != (h.type == CHUNK_INFO)) return;
            if (h.type == CHUNK_INFO) {
                info.assign(content.begin(), content.end());
            } else if (h.type == CHUNK_SENSORS) {
                sensors = h;
                sensors_at = at;
            } else if (h.type == CHUNK_FACING) {
                facing = h;
                facing_at = at;
            } else if (h.type == CHUNK_AROUND) {
                if (around.empty() || (h.begin >= around.back().head.end && h.begin > around.back().head.begin)) around.push_back({h, at});
            } else if (h.type == CHUNK_STATES) {
                size_t used = 0;
                if (entries.empty() ? h.begin != 0 : h.begin <= entries.back().head.end) return;
                if (!decodeMoments(content, h, found, used)) return;
                Entry e;
                e.head = h;
                e.at = at;
                if (sensors.size && sensors.begin == h.begin) { e.sensors = sensors; e.sensors_at = sensors_at; }
                if (facing.size && facing.begin == h.begin) { e.facing = facing; e.facing_at = facing_at; }
                entries.push_back(e);
                if (moments.size() < kMaxMoments) moments.insert(moments.end(), found.begin(), found.end());
            }                                    // other types: from a later version, not needed
            at += h.size;
        }
    }

    std::FILE* file_ = nullptr;
};

/// Without places, a trip shows how the car moved but not where or when.
void removePlaces(LiveState& s) {
    s.ego.gps_ok = false;
    s.ego.lat = s.ego.lon = 0;
    s.ego.altitude = 0;
    s.ego.heading = 0;
    s.ego.gps_accuracy = kInf;
}

/// Keeps the entries between two times and lets the rest of the trip start at `begin`.
template <class Entry>
void cut(std::vector<Entry>& list, int64_t begin, int64_t end) {
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Entry& e) { return toMs(e.t) < begin || toMs(e.t) > end; }), list.end());
    for (Entry& e : list) e.t = static_cast<double>(toMs(e.t) - begin) / 1000.0;
}

} // namespace

struct TripReader::Impl {
    std::unique_ptr<TripFile> file;
    std::mutex mutex;                            ///< Protects everything below and the file position
    struct Slot { size_t chunk = SIZE_MAX; bool good = false; TripBlock block; };
    Slot   slots[2];                             ///< Two, because states are mixed across chunk borders
    size_t last_slot = 0;
    Bytes  content;
    size_t around_chunk = SIZE_MAX;
    AroundPlayer player;

    const std::vector<LiveState>* states(size_t chunk) {
        if (slots[last_slot].chunk != chunk) last_slot = 1 - last_slot;
        Slot& s = slots[last_slot];
        if (s.chunk != chunk) {
            const Entry& e = file->entries[chunk];
            s.chunk = chunk;
            s.good = file->load(e.at, e.head.size, content) && decodeStates(content, e.head, s.block);
            if (s.good && e.facing.size && file->load(e.facing_at, e.facing.size, content)) decodeFacing(content, s.block);
        }
        return s.good ? &s.block.states : nullptr;
    }
    /// The street around at the time `t`.
    std::shared_ptr<const Surroundings> around(Time t, const EgoMotion& ego) {
        const int64_t ms = toMs(t);
        const auto later = std::upper_bound(file->around.begin(), file->around.end(), ms,
                                            [](int64_t v, const AroundEntry& e) { return v < int64_t{e.head.begin}; });
        if (later == file->around.begin()) return nullptr;
        const size_t chunk = static_cast<size_t>(later - file->around.begin()) - 1;
        const AroundEntry& e = file->around[chunk];
        if (ms > int64_t{e.head.end} + kAroundKept) return nullptr;
        if (chunk != around_chunk) {
            around_chunk = chunk;
            if (file->load(e.at, e.head.size, content)) player.open(content, e.head); else player.close();
        }
        const AroundShot* shot = player.at(ms);
        if (!shot || ms - shot->ms > kAroundKept) return nullptr;
        return seenLater(*shot, player.following(), t, ego.speed, ego.yaw_rate);
    }
};

TripReader::TripReader() : impl_(std::make_unique<Impl>()) {}
TripReader::~TripReader() = default;

bool TripReader::open(const std::string& path) {
    auto file = std::make_unique<TripFile>();
    const bool good = file->open(path);
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->file = good ? std::move(file) : nullptr;
    for (Impl::Slot& s : impl_->slots) s = {};
    impl_->around_chunk = SIZE_MAX;
    impl_->player.close();
    return good;
}

float TripReader::duration() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->file ? static_cast<float>(impl_->file->entries.back().head.end) / 1000.0f : 0;
}

std::string TripReader::info() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->file ? impl_->file->info : std::string();
}

std::vector<TripReader::Moment> TripReader::moments() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<Moment> out;
    if (impl_->file)
        for (const TimedMoment& m : impl_->file->moments) out.push_back({static_cast<float>(m.ms) / 1000.0f, m.kind});
    return out;
}

bool TripReader::stateAt(Time t, LiveState& out) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->file || std::isnan(t)) return false;
    const std::vector<Entry>& entries = impl_->file->entries;
    t = std::clamp(t, 0.0, static_cast<double>(entries.back().head.end) / 1000.0);

    // Last chunk that begins at or before t, then the last such state in it.
    const auto later = std::upper_bound(entries.begin(), entries.end(), t,
                                        [](Time v, const Entry& e) { return v < static_cast<double>(e.head.begin) / 1000.0; });
    const size_t chunk = static_cast<size_t>(later - entries.begin()) - 1;
    const std::vector<LiveState>* states = impl_->states(chunk);
    if (!states) return false;
    const auto after = std::upper_bound(states->begin(), states->end(), t, [](Time v, const LiveState& s) { return v < s.t; });
    const LiveState& a = *(after - 1);
    const LiveState* b = after != states->end() ? &*after : nullptr;
    if (!b && chunk + 1 < entries.size()) {
        const std::vector<LiveState>* next = impl_->states(chunk + 1);
        if (next) b = &next->front();
    }
    if (!b) {
        out = a;
    } else if (b->t - a.t <= kGap) {
        interpolate(a, *b, static_cast<float>((t - a.t) / (b->t - a.t)), out);
    } else if (t - a.t < kHold) {
        out = a;
    } else {                                     // nothing was recorded here
        out = LiveState();
        out.demo = a.demo;
        out.view.sight = Sight::BLIND;
        out.t = t;
        return true;
    }
    out.t = t;
    out.around = impl_->around(t, out.ego);
    return true;
}

bool TripReader::exportCopy(const std::string& from, const std::string& to, bool keep_places, float t_begin, float t_end) {
    TripFile in;
    if (std::isnan(t_begin) || std::isnan(t_end) || !in.open(from)) return false;
    const int64_t last = in.entries.back().head.end;
    const auto limited = [&](float t) { return toMs(std::clamp(static_cast<double>(t), 0.0, static_cast<double>(last) / 1000.0)); };
    const int64_t begin = limited(t_begin), end = limited(t_end);
    if (begin > end) return false;

    const std::string part = to + ".part";       // `to` appears only when it is complete
    ChunkFile out;
    if (!out.create(part, true)) return false;
    // The information is free text from the app and contains the start time.
    const std::string info = keep_places ? in.info : "{}";
    Bytes data = tripHeader(keep_places ? in.flags : static_cast<uint16_t>(in.flags | kTripAnonymous));
    appendChunk(data, CHUNK_INFO, 0, 0, Bytes(info.begin(), info.end()));

    // The street is a place that somebody could find again, so it belongs to the places.
    size_t next_around = keep_places ? 0 : in.around.size();
    const auto addAround = [&](Bytes& to_data, int64_t start, int64_t until) {
        for (; next_around < in.around.size() && int64_t{in.around[next_around].head.end} <= until; ++next_around) {
            const AroundEntry& a = in.around[next_around];
            Bytes old, content;
            uint32_t first = 0, last_shot = 0;
            if (start < 0 || int64_t{a.head.end} < start || int64_t{a.head.begin} > end || !in.load(a.at, a.head.size, old)) continue;
            if (copyAround(old, a.head, start, end, content, first, last_shot)) appendChunk(to_data, CHUNK_AROUND, first, last_shot, content);
        }
    };

    int64_t   zero = -1;                         // first copied state becomes the start
    bool      good = true;
    Bytes     content;
    TripBlock block;
    for (const Entry& e : in.entries) {
        if (e.head.end < begin || e.head.begin > end) continue;
        block.clear();
        if (!in.load(e.at, e.head.size, content) || !decodeStates(content, e.head, block)) break;
        if (e.facing.size && in.load(e.facing_at, e.facing.size, content)) decodeFacing(content, block);
        if (keep_places && e.sensors.size)
            if (!in.load(e.sensors_at, e.sensors.size, content) || !decodeSensors(content, e.sensors, block)) break;
        if (zero < 0)
            for (const LiveState& s : block.states) if (toMs(s.t) >= begin) { zero = toMs(s.t); break; }
        if (zero < 0) continue;
        cut(block.states, zero, end);
        cut(block.imu, zero, end);
        cut(block.gps, zero, end);
        cut(block.pressure, zero, end);
        for (LiveState& s : block.states) {
            if (s.alert.kind != AlertKind::NONE) s.alert.since -= static_cast<double>(zero) / 1000.0;
            if (!keep_places) removePlaces(s);
        }
        std::vector<TimedMoment> moments;
        for (const TimedMoment& m : block.moments) if (m.ms >= zero && m.ms <= end) moments.push_back({m.ms - zero, m.kind});
        block.moments.swap(moments);
        appendBlock(data, block);
        addAround(data, zero, e.head.end);
        good = good && out.append(data);
        data.clear();
        if (!good) break;
    }
    addAround(data, zero, kLatest);
    if (good && !data.empty() && zero >= 0) good = out.append(data);
    out.close();
    good = good && zero >= 0 && std::rename(part.c_str(), to.c_str()) == 0;
    if (!good) std::remove(part.c_str());
    return good;
}

} // namespace miles
