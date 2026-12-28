/// Damaged and hostile trip files must never crash the reader or give impossible values.
///
/// usage: test_trip_fuzz [number of files] [seed]
/// Most files get correct checksums again after the damage, so that the decoder
/// behind them is reached as well. Meant to be run with the address sanitizer.

#include "check.hpp"
#include "street_samples.hpp"
#include "trip_samples.hpp"
#include "../../src/drive/trip_format.hpp"
#include <cstdlib>
#include <cstring>

using namespace samples;

namespace {

struct Part { ChunkHead head; Bytes content; };

std::vector<Part> split(const std::string& file) {
    std::vector<Part> parts;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(file.data());
    for (size_t at = kTripHeaderSize; at + kChunkHeadSize <= file.size();) {
        Part c;
        c.head = readChunkHead(p + at);
        at += kChunkHeadSize;
        c.content.assign(p + at, p + at + c.head.size);
        at += c.head.size;
        parts.push_back(c);
    }
    return parts;
}

class Damage {
public:
    explicit Damage(uint32_t seed) : random_(seed) {}
    size_t below(size_t n) { return n ? random_() % n : 0; }

    /// Changes some bytes of `b`: single bits, extreme values, cuts, insertions.
    void bytes(Bytes& b) {
        for (size_t k = 1 + below(4); k > 0 && !b.empty(); --k) {
            const size_t at = below(8) ? below(b.size()) : below(std::min<size_t>(b.size(), 12));    // often the beginning
            switch (below(7)) {
                case 0: b[at] ^= static_cast<uint8_t>(1u << below(8)); break;
                case 1: b[at] = static_cast<uint8_t>(random_()); break;
                case 2: b[at] = below(2) ? 0xFF : 0x00; break;
                case 3: b.resize(at); break;
                case 4: b.insert(b.begin() + static_cast<ptrdiff_t>(at), 1 + below(16), static_cast<uint8_t>(random_())); break;
                case 5: for (size_t i = at; i < std::min(b.size(), at + 32); ++i) b[i] = static_cast<uint8_t>(random_()); break;
                default: b.erase(b.begin() + static_cast<ptrdiff_t>(at)); break;
            }
        }
    }
    uint32_t number(uint32_t old) {
        switch (below(6)) {
            case 0: return 0;
            case 1: return 0xFFFFFFFF;
            case 2: return static_cast<uint32_t>(random_());
            case 3: return old + 1;
            case 4: return old - 1;
            default: return 1u << below(32);
        }
    }
    std::string hostile(const std::string& good, std::vector<Part> parts) {
        Bytes out;
        if (below(5) == 0) {                     // damage without repair, as storage does it
            out.assign(good.begin(), good.end());
            bytes(out);
            return {out.begin(), out.end()};
        }
        for (size_t k = 1 + below(3); k > 0 && !parts.empty(); --k) {
            Part& c = parts[below(parts.size())];
            switch (below(10)) {
                case 0: c.head.begin = number(c.head.begin); break;
                case 1: c.head.end = number(c.head.end); break;
                case 2: c.head.type = static_cast<uint8_t>("ISRZFW"[below(6)]); break;
                case 3: parts.erase(parts.begin() + static_cast<ptrdiff_t>(below(parts.size()))); break;
                case 4: { const Part copy = c; parts.insert(parts.begin() + static_cast<ptrdiff_t>(below(parts.size())), copy); break; }
                default: bytes(c.content); break;
            }
        }
        out = tripHeader(static_cast<uint16_t>(below(3)));
        for (const Part& c : parts) appendChunk(out, static_cast<ChunkType>(c.head.type), c.head.begin, c.head.end, c.content);
        if (below(20) == 0) out.resize(below(out.size()));
        return {out.begin(), out.end()};
    }

private:
    std::mt19937 random_;
};

/// Every enumeration in range, every number a number.
bool plausible(const LiveState& s) {
    bool ok = s.t >= 0 && s.view.sight <= Sight::BLIND && s.view.reason <= SightReason::SHAKING && s.alert.kind < AlertKind::COUNT &&
              s.alert.level <= AlertLevel::CRITICAL && s.limit.source <= SignSource::CAMERA && s.limit.kmh >= -1 && s.limit.kmh <= 300 &&
              s.perf.tier >= 0 && s.perf.tier <= 2 && s.tracks.size() <= 2 * kMaxTracks;
    for (float v : {s.ego.speed, s.ego.accel, s.ego.yaw_rate, s.ego.heading, s.lanes.curvature, s.lanes.left.c3, s.lanes.right2.x_end, s.pose.height,
                    s.limit.distance, s.perf.latency_ms}) ok = ok && std::isfinite(v);
    ok = ok && std::isfinite(s.ego.lat) && std::isfinite(s.ego.lon) && !std::isnan(s.headway) && !std::isnan(s.ego.speed_sigma);
    for (const Track& o : s.tracks)
        ok = ok && o.cls < ObjClass::COUNT && std::isfinite(o.x) && std::isfinite(o.y) && std::isfinite(o.vx) && std::isfinite(o.box.x1) &&
             !std::isnan(o.ttc) && !std::isnan(o.sigma_x) && std::isfinite(o.heading) && !std::isnan(o.heading_sigma) && std::isfinite(o.body.length + o.body.ahead);
    if (!s.around) return ok;
    const Surroundings& a = *s.around;
    ok = ok && std::isfinite(a.t) && a.things.size() <= 250 && a.arms.size() <= 30;
    for (const Thing& o : a.things)
        ok = ok && o.kind < ThingKind::COUNT && o.colour <= LightColour::OFF && std::abs(o.arrow) <= 1 && std::isfinite(o.x + o.y + o.width + o.height + o.heading + o.confidence);
    for (const RoadArm& o : a.arms) ok = ok && std::isfinite(o.x + o.y + o.heading + o.width);
    for (const RoadEdge* e : {&a.left, &a.right}) {
        ok = ok && e->kind <= EdgeKind::PAINTED && e->points.size() == e->open.size() && e->points.size() <= 120;
        for (const RoadEdge::Point& p : e->points) ok = ok && std::isfinite(p.x + p.y + p.sigma);
    }
    if (a.ground) {
        const GroundMap& g = *a.ground;
        ok = ok && g.rows > 0 && g.columns > 0 && g.cell > 0 && std::isfinite(g.x + g.y + g.heading) &&
             g.surface.size() == static_cast<size_t>(g.rows) * static_cast<size_t>(g.columns) && g.sure.size() == g.surface.size();
        for (uint8_t k : g.surface) ok = ok && k < static_cast<uint8_t>(Surface::COUNT);
    }
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    const long files = argc > 1 ? std::atol(argv[1]) : 3000;
    Damage damage(argc > 2 ? static_cast<uint32_t>(std::atol(argv[2])) : 1);
    const Folder folder;
    const std::string path = folder.file("good"), bad = folder.file("bad"), copy = folder.file("copy");
    std::vector<std::string> good;
    for (int cars : {0, 2, 12}) {
        TripWriter w;
        const std::string name = path + std::to_string(cars);
        CHECK(w.open(name, "{\"start\":1}"));
        if (cars == 2) Drive(cars).record(w, 5);
        else {                                   // with the street around
            Drive drive(cars);
            Street street(1);
            for (int i = 0; i < 80; ++i) {
                LiveState s = drive.at(i / 10.0);
                for (Track& o : s.tracks) { o.heading = 1; o.heading_sigma = 0.2f; o.body = {2, 0, 4, 2, 1.5f}; }
                street.light = i > 33 ? LightColour::GREEN : LightColour::RED;
                street.axes = i > 60 ? 8 : 7;
                s.around = street.at(s.t);
                street.drive(12, i > 40 ? 0.2 : 0, 0.1);
                w.state(s);
            }
        }
        CHECK(w.close());
        good.push_back(readAll(name));
    }
    long opened = 0, played = 0, impossible = 0;
    for (long n = 0; n < files; ++n) {
        const std::string& g = good[damage.below(good.size())];
        writeAll(bad, damage.hostile(g, split(g)));
        TripReader r;
        if (!r.open(bad)) continue;
        ++opened;
        const double d = static_cast<double>(r.duration());
        r.info();
        for (const TripReader::Moment& m : r.moments()) if (!(m.t >= 0 && static_cast<double>(m.t) <= d + 0.01 && m.kind < AlertKind::COUNT)) ++impossible;
        LiveState s;
        for (double t : {0.0, d / 2, d, 0.05, 1.45, 1.5, 3.02, -1e300, 1e300, d * static_cast<double>(damage.below(1000)) / 1000}) {
            if (!r.stateAt(t, s)) continue;
            ++played;
            if (!plausible(s)) ++impossible;
        }
        if (damage.below(4) == 0 && TripReader::exportCopy(bad, copy, damage.below(2), static_cast<float>(damage.below(3)), 1e9f)) {
            TripReader c;                        // what we write ourselves is always good
            if (!c.open(copy) || !c.stateAt(static_cast<double>(c.duration()), s) || !plausible(s)) ++impossible;
        }
    }
    std::printf("%ld files, %ld opened, %ld states played, %ld impossible\n", files, opened, played, impossible);
    CHECK(impossible == 0);
    CHECK(opened > files / 3 && played > files);
    return REPORT();
}
