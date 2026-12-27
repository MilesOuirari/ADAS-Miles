#include "trip_format.hpp"
#include "range_coder.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace miles {
namespace {

constexpr char kMagic[8] = {'M', 'I', 'L', 'E', 'S', 'T', 'R', 'P'};

void put(Bytes& out, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
uint32_t get(const uint8_t* p, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(p[i]) << (8 * i);
    return v;
}

/// Stored numbers stay below 2^38, so sums and differences fit the number code.
constexpr int64_t kLargest = int64_t{1} << 38;

/// The last value of a field and how it changed, to predict the next one.
struct Cell { int64_t last = 0, change = 0; bool known = false; };

/**
 * Walks through the fields of a record in a fixed order. Every field has its own
 * learned model; only the difference to the prediction is stored. While reading,
 * the members are filled in instead.
 */
template <class Coder>
class Fields {
public:
    Fields(Coder& coder, std::vector<NumberModel>& models) : c_(coder), models_(models) {}

    /// `cells` holds the record to compare with, and afterwards the new one.
    void begin(std::vector<Cell>& cells) { cells_ = &cells; at_ = 0; }

    void whole(int64_t& v, bool steady_change = false) {
        if (models_.size() <= at_) models_.resize(at_ + 1);
        if (cells_->size() <= at_) cells_->resize(at_ + 1);
        Cell& cell = (*cells_)[at_];
        // First values are large. A common model for them keeps the others tuned to changes.
        NumberModel& m = cell.known ? models_[at_] : first_values_;
        ++at_;
        const int64_t expected = steady_change ? limit(cell.last + cell.change) : cell.last;
        int64_t difference = v - expected;
        codeNumber(c_, m, difference);
        if (Coder::kReading) v = limit(expected + difference);
        cell.change = cell.known ? v - cell.last : 0;
        cell.known = true;
        cell.last = v;
    }
    /// A finite number, rounded to multiples of `step`.
    template <class Real>
    void number(Real& v, double step, bool steady_change = false) {
        int64_t q = Coder::kReading ? 0 : quantised(static_cast<double>(v) / step);
        whole(q, steady_change);
        if (Coder::kReading) v = static_cast<Real>(static_cast<double>(q) * step);
    }
    /// A number that may be infinite = unknown.
    void maybe(float& v, double step) {
        bool known = std::isfinite(v);
        flag(known);
        if (known) number(v, step);
        else { skip(); if (Coder::kReading) v = kInf; }
    }
    /// Stored as 1/v: exact when small, unknown when very large.
    void inverse(float& v, double step) {
        float i = !Coder::kReading && std::isfinite(v) ? 1.0f / std::max(v, 0.01f) : 0.0f;
        number(i, step);
        if (Coder::kReading) v = i > 0 ? 1.0f / i : kInf;
    }
    void flag(bool& v) {
        int64_t q = v;
        whole(q);
        if (Coder::kReading) { if (q < 0 || q > 1) c_.fail(); v = q == 1; }
    }
    template <class Enum>
    void choice(Enum& v, int count) {
        int64_t q = static_cast<int64_t>(v);
        whole(q);
        if (Coder::kReading) { if (q < 0 || q >= count) { c_.fail(); q = 0; } v = static_cast<Enum>(q); }
    }
    void count(uint32_t& v) {
        int64_t q = v;
        whole(q);
        if (Coder::kReading) { if (q < 0 || q > UINT32_MAX) { c_.fail(); q = 0; } v = static_cast<uint32_t>(q); }
    }
    void integer(int& v, int lowest, int highest) {
        int64_t q = std::clamp(v, lowest, highest);
        whole(q);
        if (Coder::kReading) { if (q < lowest || q > highest) { c_.fail(); q = lowest; } v = static_cast<int>(q); }
    }
    /// Seconds in whole milliseconds after `begin`.
    void time(Time& t, int64_t begin = 0, bool steady_change = false) {
        int64_t q = Coder::kReading || !std::isfinite(t) ? 0 : toMs(std::clamp(t, -1e8, 1e8)) - begin;
        whole(q, steady_change);
        if (Coder::kReading) t = static_cast<double>(begin + q) / 1000.0;
    }

private:
    void skip() { ++at_; if (cells_->size() < at_) cells_->resize(at_); }
    static int64_t limit(int64_t v) { return std::clamp(v, -kLargest, kLargest); }
    static int64_t quantised(double v) {
        return std::isfinite(v) ? static_cast<int64_t>(std::llround(std::clamp(v, -1e11, 1e11))) : 0;
    }

    Coder& c_;
    std::vector<NumberModel>& models_;
    NumberModel first_values_;
    std::vector<Cell>* cells_ = nullptr;
    size_t at_ = 0;
};

template <class F>
void visitLine(F& f, LaneLine& l) {
    f.number(l.c0, 0.01);
    f.number(l.c1, 0.001);
    f.number(l.c2, 4e-5);
    f.number(l.c3, 1e-6);
    f.number(l.x_begin, 1);
    f.number(l.x_end, 1);
    f.number(l.confidence, 0.05);
    f.flag(l.dashed);
}

/// All members of LiveState except the road users, with their precision.
template <class F>
void visitState(F& f, LiveState& s) {
    f.flag(s.demo);
    EgoMotion& e = s.ego;
    f.number(e.speed, 0.01, true);
    f.maybe(e.speed_sigma, 0.02);
    f.number(e.accel, 0.05);
    f.number(e.lateral, 0.05);
    f.number(e.yaw_rate, 0.001);
    f.number(e.pitch_offset, 0.0005);
    f.number(e.slope, 0.0005);
    f.flag(e.slope_valid);
    f.flag(e.gps_ok);
    f.number(e.lat, 1e-6, true);
    f.number(e.lon, 1e-6, true);
    f.number(e.altitude, 0.1);
    f.number(e.heading, 0.001);
    f.maybe(e.gps_accuracy, 0.2);
    f.number(s.pose.pitch, 1e-4);
    f.number(s.pose.yaw, 1e-4);
    f.number(s.pose.roll, 1e-4);
    f.number(s.pose.height, 0.005);
    f.number(s.pose.progress, 0.01);
    f.flag(s.pose.valid);
    for (LaneLine* l : {&s.lanes.left, &s.lanes.right, &s.lanes.left2, &s.lanes.right2}) visitLine(f, *l);
    f.number(s.lanes.width, 0.02);
    f.number(s.lanes.curvature, 1e-5);
    f.flag(s.lanes.valid);
    f.count(s.lead_id);
    f.maybe(s.headway, 0.02);
    f.integer(s.limit.kmh, -1, 300);
    f.number(s.limit.confidence, 0.02);
    f.number(s.limit.distance, 1, true);
    f.flag(s.limit.wet_only);
    f.choice(s.limit.source, 2);
    f.choice(s.view.sight, 3);
    f.choice(s.view.reason, 6);
    f.choice(s.alert.kind, static_cast<int>(AlertKind::COUNT));
    f.choice(s.alert.level, 4);
    f.count(s.alert.serial);
    f.time(s.alert.since);
    f.count(s.alert.track);
    f.number(s.perf.vision_fps, 0.5);
    f.number(s.perf.latency_ms, 2);
    f.integer(s.perf.tier, 0, 2);
}

template <class F>
void visitTrack(F& f, Track& o) {
    f.count(o.id);
    f.choice(o.cls, static_cast<int>(ObjClass::COUNT));
    f.number(o.score, 0.05);
    f.number(o.x, 0.05, true);
    f.number(o.y, 0.02);
    f.number(o.vx, 0.1);
    f.number(o.vy, 0.1);
    f.number(o.ax, 0.2);
    f.maybe(o.sigma_x, 0.2);
    f.inverse(o.ttc, 0.005);
    f.number(o.width, 0.05);
    f.number(o.height, 0.05);
    f.number(o.length, 0.05);
    f.number(o.age, 0.1, true);
    f.number(o.unseen, 0.05);
    f.flag(o.in_path);
    f.flag(o.reliable);
    f.number(o.box.x0, 2);
    f.number(o.box.y0, 2);
    f.number(o.box.x1, 2);
    f.number(o.box.y1, 2);
}

/// A road user of the state before: its stored fields.
struct TrackMemory { uint32_t id = 0; std::vector<Cell> cells; };

/// The states of a chunk. When reading, `states` already has its final size.
template <class Coder>
void codeStates(Coder& c, int64_t begin, std::vector<LiveState>& states) {
    std::vector<NumberModel> head_models, body_models, track_models;
    std::vector<Cell> head_cells, body_cells;
    Fields<Coder> head(c, head_models), body(c, body_models), road(c, track_models);
    BitModel    is_new;
    NumberModel jump_model;
    std::vector<TrackMemory> before, now;
    int64_t ms = begin;
    for (size_t n = 0; n < states.size() && c.ok(); ++n) {
        LiveState& s = states[n];
        head.begin(head_cells);
        int64_t step  = Coder::kReading ? 0 : toMs(s.t) - ms;
        int64_t count = static_cast<int64_t>(std::min(s.tracks.size(), kMaxTracks));
        head.whole(step);
        head.whole(count);
        if (step < (n ? 1 : 0) || step > INT32_MAX || count < 0 || count > static_cast<int64_t>(kMaxTracks)) return c.fail();
        ms += step;
        if (Coder::kReading) {
            s.t = static_cast<double>(ms) / 1000.0;
            s.tracks.assign(static_cast<size_t>(count), Track{});
        }
        body.begin(body_cells);
        visitState(body, s);

        // Every road user is compared with itself in the state before. There it
        // usually stood right behind the one we just had.
        now.assign(static_cast<size_t>(count), TrackMemory{});
        int64_t expected = 0;
        for (size_t i = 0; i < now.size() && c.ok(); ++i) {
            Track& o = s.tracks[i];
            const auto known = std::find_if(before.begin(), before.end(), [&](const TrackMemory& m) { return m.id == o.id; });
            bool fresh = known == before.end();
            c.bit(is_new, fresh);
            if (!fresh) {
                int64_t jump = (known - before.begin()) - expected;
                codeNumber(c, jump_model, jump);
                const int64_t place = expected + jump;
                if (place < 0 || place >= static_cast<int64_t>(before.size())) return c.fail();
                now[i].cells = before[static_cast<size_t>(place)].cells;
                expected = place + 1;
            }
            road.begin(now[i].cells);
            visitTrack(road, o);
            now[i].id = o.id;
        }
        before.swap(now);
    }
}

template <class Coder>
void visitVector(Fields<Coder>& f, Vec3& v, double step) { f.number(v.x, step); f.number(v.y, step); f.number(v.z, step); }

/// Number of entries of a list, then the entries through `visit`.
template <class Coder, class Entry, class Visit>
void codeList(Coder& c, std::vector<Entry>& list, Visit visit) {
    uint64_t n = std::min(list.size(), kMaxPerChunk);
    c.bits(n, 10);
    if (Coder::kReading) list.assign(n, Entry{});
    std::vector<NumberModel> models;
    std::vector<Cell> cells;
    Fields<Coder> f(c, models);
    for (size_t i = 0; i < n && c.ok(); ++i) { f.begin(cells); visit(f, list[i]); }
}

template <class Coder>
void codeSensors(Coder& c, int64_t begin, TripBlock& b) {
    codeList(c, b.imu, [&](auto& f, TripBlock::Imu& i) {
        f.time(i.t, begin, true);
        visitVector(f, i.accel, 0.02);
        visitVector(f, i.gyro, 0.001);
    });
    codeList(c, b.gps, [&](auto& f, GpsFix& g) {
        f.time(g.t, begin, true);
        f.number(g.lat, 1e-7, true);
        f.number(g.lon, 1e-7, true);
        f.number(g.altitude, 0.1);
        f.number(g.speed, 0.01);
        f.number(g.heading, 0.001);
        f.maybe(g.accuracy, 0.1);
        f.maybe(g.speed_accuracy, 0.01);
        f.flag(g.has_speed);
        f.flag(g.has_heading);
        f.flag(g.has_altitude);
    });
    codeList(c, b.pressure, [&](auto& f, TripBlock::Pressure& p) {
        f.time(p.t, begin, true);
        f.number(p.hpa, 0.01);
    });
}

} // namespace

uint32_t crc32(const uint8_t* data, size_t size, uint32_t crc) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
        return t;
    }();
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

Bytes tripHeader(uint16_t flags) {
    Bytes out(kMagic, kMagic + sizeof kMagic);
    put(out, kTripVersion, 2);
    put(out, flags, 2);
    put(out, crc32(out.data(), out.size()), 4);
    return out;
}

bool readTripHeader(const uint8_t* data, uint16_t& flags) {
    if (std::memcmp(data, kMagic, sizeof kMagic) != 0 || get(data + 12, 4) != crc32(data, 12)) return false;
    flags = static_cast<uint16_t>(get(data + 10, 2));
    return get(data + 8, 2) == kTripVersion;
}

void appendChunk(Bytes& out, ChunkType type, uint32_t begin, uint32_t end, const Bytes& content) {
    const size_t start = out.size();
    out.push_back(type);
    put(out, static_cast<uint32_t>(content.size()), 4);
    put(out, begin, 4);
    put(out, end, 4);
    put(out, chunkCrc(out.data() + start, content.data(), content.size()), 4);
    out.insert(out.end(), content.begin(), content.end());
}

ChunkHead readChunkHead(const uint8_t* p) {
    ChunkHead h;
    h.type = p[0];
    h.size = get(p + 1, 4);
    h.begin = get(p + 5, 4);
    h.end = get(p + 9, 4);
    h.crc = get(p + 13, 4);
    return h;
}

uint32_t chunkCrc(const uint8_t* head, const uint8_t* content, size_t size) {
    return crc32(content, size, crc32(head, kChunkHeadSize - 4));
}

void TripBlock::clear() {
    moments.clear();
    states.clear();
    imu.clear();
    gps.clear();
    pressure.clear();
}

Bytes encodeStates(const TripBlock& block) {
    const int64_t begin = toMs(block.states.front().t);
    Bytes out;
    // Moments stand first and are not compressed, so opening a trip stays quick.
    const size_t n = std::min<size_t>(block.moments.size(), 255);
    put(out, static_cast<uint32_t>(n), 1);
    for (size_t i = 0; i < n; ++i) {
        put(out, static_cast<uint32_t>(static_cast<int32_t>(block.moments[i].ms - begin)), 4);
        put(out, static_cast<uint32_t>(block.moments[i].kind), 1);
    }
    std::vector<LiveState> states = block.states;
    put(out, static_cast<uint32_t>(states.size()), 2);
    RangeWriter w;
    codeStates(w, begin, states);
    const Bytes coded = w.finish();
    out.insert(out.end(), coded.begin(), coded.end());
    return out;
}

bool decodeMoments(const Bytes& content, const ChunkHead& head, std::vector<TimedMoment>& moments, size_t& used) {
    moments.clear();
    if (content.empty()) return false;
    const size_t n = content[0];
    used = 1 + 5 * n;
    if (content.size() < used) return false;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* p = content.data() + 1 + 5 * i;
        const int64_t ms = int64_t{head.begin} + static_cast<int32_t>(get(p, 4));
        if (p[4] == 0 || p[4] >= static_cast<uint8_t>(AlertKind::COUNT)) return false;
        moments.push_back({std::clamp<int64_t>(ms, head.begin, head.end), static_cast<AlertKind>(p[4])});
    }
    return true;
}

bool decodeStates(const Bytes& content, const ChunkHead& head, TripBlock& block) {
    size_t at = 0;
    if (!decodeMoments(content, head, block.moments, at) || content.size() < at + 2) return false;
    const size_t n = get(content.data() + at, 2);
    at += 2;
    if (n < 1 || n > kMaxPerChunk) return false;
    block.states.assign(n, LiveState());
    RangeReader r(content.data() + at, content.size() - at);
    codeStates(r, head.begin, block.states);
    return r.complete() && toMs(block.states.front().t) == head.begin && toMs(block.states.back().t) == head.end;
}

Bytes encodeSensors(const TripBlock& block, int64_t begin) {
    TripBlock copy;
    copy.imu = block.imu;
    copy.gps = block.gps;
    copy.pressure = block.pressure;
    RangeWriter w;
    codeSensors(w, begin, copy);
    return w.finish();
}

bool decodeSensors(const Bytes& content, const ChunkHead& head, TripBlock& block) {
    RangeReader r(content.data(), content.size());
    codeSensors(r, head.begin, block);
    return r.complete();
}

void appendBlock(Bytes& out, const TripBlock& block) {
    if (block.states.empty()) return;
    const uint32_t begin = static_cast<uint32_t>(toMs(block.states.front().t));
    const uint32_t end = static_cast<uint32_t>(toMs(block.states.back().t));
    if (block.sensors()) appendChunk(out, CHUNK_SENSORS, begin, end, encodeSensors(block, begin));
    appendChunk(out, CHUNK_STATES, begin, end, encodeStates(block));
}

} // namespace miles
