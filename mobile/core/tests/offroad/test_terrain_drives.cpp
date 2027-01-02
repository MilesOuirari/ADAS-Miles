#include "check.hpp"
#include "offroad/terrain_fit.hpp"
#include "terrain_drive.hpp"
#include <cstdlib>
#include <cstring>
#include <ctime>

using namespace miles;
using namespace recorded;

// Recorded drives: the height that the map tells from afar against the height on which the wheels stand later.
// MILES_OFFROAD/terrain holds one folder per drive, made by tools/offroad/prepare_terrain.py (see there).
// Every figure is the median of five parts of the drive that begin with an empty map.

namespace {

constexpr int kBands = 3, kPieces = 5;
constexpr const char* kBand[] = {" 4-8 m", " 8-15 m", "15-25 m"};
constexpr float kDegrees = 57.29578f;

int bandOf(double r) { return r < 4 || r >= 25 ? -1 : r < 8 ? 0 : r < 15 ? 1 : 2; }

/// Errors of one kind, per distance and per part of the drive.
struct Figure {
    std::array<std::array<std::vector<float>, kPieces>, kBands> e;
    void add(int band, int piece, float error) { e[static_cast<size_t>(band)][static_cast<size_t>(piece)].push_back(error); }
    float median(int band, double share) const {
        std::vector<float> m;
        for (const auto& p : e[static_cast<size_t>(band)]) if (p.size() >= 20) m.push_back(part(p, share));
        return m.size() < 3 ? NAN : middle(m);
    }
    size_t count(int band) const {
        size_t n = 0;
        for (const auto& p : e[static_cast<size_t>(band)]) n += p.size();
        return n;
    }
    void print(const char* name, const char* unit) const {
        std::printf("  %-34s", name);
        for (int b = 0; b < kBands; ++b) std::printf(" | %s: 68 %% %5.2f, 90 %% %5.2f %s", kBand[b], static_cast<double>(median(b, 0.68)), static_cast<double>(median(b, 0.9)), unit);
        std::puts("");
    }
};

/// Straight line through heights at equal distances: slope [degrees].
float slopeOf(const float* up, int n) {
    float x = 0, y = 0, xx = 0, xy = 0;
    for (int i = 0; i < n; ++i) { const float d = 0.25f * static_cast<float>(i); x += d; y += up[i]; xx += d * d; xy += d * up[i]; }
    const float m = static_cast<float>(n);
    return std::atan((m * xy - x * y) / (m * xx - x * x)) * kDegrees;
}

/// Half of the sure points give the depth its size, the other half says how good it is.
void depthAfterBending(const Drive& d, Figure& out, int& looks) {
    for (size_t i = 0; i < d.looks.size(); ++i) {
        SlamView v = d.views[d.view_of[i]];
        std::vector<SlamPoint> sure, held;
        for (const SlamPoint& p : v.points) if (p.sigma < 0.1f * p.depth && p.depth >= 1 && p.depth <= 40) sure.push_back(p);
        if (sure.size() < 30) continue;
        v.points.clear();
        for (size_t k = 0; k < sure.size(); ++k) (k % 2 ? held : v.points).push_back(sure[k]);
        offroad::FittedDepth f;
        const GroundLook& l = d.looks[i];
        if (!offroad::fitDepth(l, v, f)) continue;
        ++looks;
        const int piece = std::min(kPieces - 1, static_cast<int>(i * kPieces / d.looks.size()));
        for (const SlamPoint& p : held) {
            const int c = static_cast<int>((p.u - l.area.x0) / l.area.width() * static_cast<float>(l.depth_columns));
            const int r = static_cast<int>((p.v - l.area.y0) / l.area.height() * static_cast<float>(l.depth_rows));
            if (c < 0 || r < 0 || c >= l.depth_columns || r >= l.depth_rows || p.v < l.area.y0 || p.u < l.area.x0 || bandOf(static_cast<double>(p.depth)) < 0) continue;
            const float z = f.ahead[static_cast<size_t>(r * l.depth_columns + c)];
            if (z > 0) out.add(bandOf(static_cast<double>(p.depth)), piece, 100 * (z / p.depth - 1));
        }
    }
}

/// Does the map see that the slope changes ahead, which the driver does not feel yet? Against how the car stands now.
struct Changes { int large = 0, seen = 0, small = 0, false_alarm = 0; };

struct Result { Changes change; Figure height, level, plane, points, slope_short, slope_wide, slope_plane, share; std::array<int, kBands> wanted{}, seen{}, hidden{}; };

void heights(const Drive& d, Result& out, std::vector<float>& ms, int& sized, int& looks) {
    const std::vector<Wheel> line = wheelLine(d);
    const double begin = d.views.front().pose.t, length = d.views.back().pose.t - begin;
    for (int piece = 0; piece < kPieces; ++piece) {
        const double from = begin + length * piece / kPieces, to = from + length / kPieces;
        TerrainMap map, sparse;
        size_t li = 0;
        for (size_t i = 0; i < d.views.size(); ++i) {
            const SlamView& v = d.views[i];
            if (v.pose.t < from || v.pose.t > to) continue;
            map.drove(v.pose, d.lens_height, 0);
            sparse.drove(v.pose, d.lens_height, 0);
            while (li < d.looks.size() && d.view_of[li] < i) ++li;
            if (li >= d.looks.size() || d.view_of[li] != i) continue;
            const std::clock_t t = std::clock();
            sized += map.add(d.looks[li], v);
            ms.push_back(1000 * static_cast<float>(std::clock() - t) / CLOCKS_PER_SEC);
            ++looks;
            sparse.add(v);
            const auto net = map.sheet(), few = sparse.sheet();
            const auto foot = toGround(v.pose, d.drives, d.lens_height);
            const double up0 = -(v.pose.place[2] + foot[2]), n = static_cast<double>(d.lens_height);
            size_t w = 0;
            while (w < line.size() && line[w].way <= v.pose.way) ++w;
            for (; w < line.size() && line[w].t <= to && line[w].way < v.pose.way + 40; ++w) {
                const Wheel& q = line[w];
                const double dx = q.x - v.pose.place[0], dy = q.y - v.pose.place[1];
                const int band = bandOf(std::hypot(dx, dy));
                const TerrainCell* c = net ? net->at(q.x, q.y) : nullptr;
                if (band < 0 || (c && (c->flags & TerrainCell::DRIVEN))) continue;
                const size_t b = static_cast<size_t>(band);
                ++out.wanted[b];
                // Without any map: the ground goes on level, or as steep as the car stands.
                out.level.add(band, piece, static_cast<float>(up0 - q.up));
                const double tilted = up0 + (foot[0] / n * dx + foot[1] / n * dy) / (foot[2] / n);
                out.plane.add(band, piece, static_cast<float>(tilted - q.up));
                if (c && (c->flags & TerrainCell::HIDDEN)) ++out.hidden[b];
                if (c && (c->flags & TerrainCell::SEEN)) {
                    ++out.seen[b];
                    out.height.add(band, piece, c->up - static_cast<float>(q.up));
                    out.share.add(band, piece, (c->up - static_cast<float>(q.up)) / c->sigma);
                }
                if (const TerrainCell* p = few ? few->at(q.x, q.y) : nullptr; p && (p->flags & TerrainCell::SEEN) && !(p->flags & TerrainCell::DRIVEN))
                    out.points.add(band, piece, p->up - static_cast<float>(q.up));
                for (const int reach : {5, 10}) {      // 1.25 and 2.5 m along the way
                    float told[11], true_up[11];
                    bool whole = w + static_cast<size_t>(reach) < line.size() && line[w + static_cast<size_t>(reach)].t <= to;
                    for (int k = 0; whole && k <= reach; ++k) {
                        const Wheel& o = line[w + static_cast<size_t>(k)];
                        const TerrainCell* s = net ? net->at(o.x, o.y) : nullptr;
                        whole = s && (s->flags & TerrainCell::SEEN) && !(s->flags & TerrainCell::DRIVEN);
                        if (whole) { told[k] = s->up; true_up[k] = static_cast<float>(o.up); }
                    }
                    if (!whole) continue;
                    const float truth = slopeOf(true_up, reach + 1);
                    (reach == 5 ? out.slope_short : out.slope_wide).add(band, piece, slopeOf(told, reach + 1) - truth);
                    if (reach == 10) {
                        const double along = (foot[0] * dx + foot[1] * dy) / std::hypot(dx, dy) / foot[2];
                        const float stands = static_cast<float>(std::atan(along)) * kDegrees;
                        out.slope_plane.add(band, piece, stands - truth);
                        if (band == 2) continue;
                        const float change = truth - stands, seen = slopeOf(told, reach + 1) - stands;
                        if (std::fabs(change) > 8) { ++out.change.large; out.change.seen += seen * change > 0 && std::fabs(seen) > 4; }
                        if (std::fabs(change) < 4) { ++out.change.small; out.change.false_alarm += std::fabs(seen) > 8; }
                    }
                }
            }
        }
    }
}

/// Says "reached" or "MISSED". What the plan wants is not loosened here: missing it is a result, see the end of the output.
bool wanted(const char* what, const Figure& f, const std::array<double, kBands>& limit, const char* unit) {
    bool all = true;
    for (int b = 0; b < kBands; ++b) {
        const double v = static_cast<double>(f.median(b, 0.68));
        const bool good = v <= limit[static_cast<size_t>(b)];
        all = all && good;
        std::printf("  WANTED %s %s: %.2f %s, got %.2f: %s\n", what, kBand[b], limit[static_cast<size_t>(b)], unit, v, good ? "reached" : "MISSED");
    }
    return all;
}

/// `guard`: what was measured when this was written, and a third more. It only notices when something breaks. Null: measures only.
void drive(const std::string& root, const char* name, const std::array<double, kBands>* guard) {
    Drive d;
    if (!d.read(root + "/" + name)) { std::printf("%s: skipped, not prepared\n", name); return; }
    std::printf("%s: %zu key pictures, %zu looks, lens %.2f m above the ground\n", name, d.views.size(), d.looks.size(), static_cast<double>(d.lens_height));
    Figure bent;
    int fitted = 0;
    depthAfterBending(d, bent, fitted);
    std::printf("  depth after bending: %d looks with 30 sure points or more; held out points %zu / %zu / %zu\n", fitted, bent.count(0), bent.count(1), bent.count(2));
    bent.print("depth, points held out", "%");
    wanted("depth", bent, {6, 11, 12}, "%");
    Result r;
    std::vector<float> ms;
    int sized = 0, looks = 0;
    heights(d, r, ms, sized, looks);
    std::printf("  %d of %d looks had enough points for heights; one look %.1f ms, 95 %% below %.1f ms\n", sized, looks, static_cast<double>(part(ms, 0.5)),
                static_cast<double>(part(ms, 0.95)));
    std::printf("  of the ground driven over later: seen %d / %d / %d %%, falsely or truly hidden %.1f / %.1f / %.1f %%\n", 100 * r.seen[0] / std::max(1, r.wanted[0]),
                100 * r.seen[1] / std::max(1, r.wanted[1]), 100 * r.seen[2] / std::max(1, r.wanted[2]), 100.0 * r.hidden[0] / std::max(1, r.wanted[0]),
                100.0 * r.hidden[1] / std::max(1, r.wanted[1]), 100.0 * r.hidden[2] / std::max(1, r.wanted[2]));
    r.height.print("height, map", "m");
    r.points.print("height, points without network", "m");
    r.plane.print("height, no map: as the car stands", "m");
    r.level.print("height, no map: level", "m");
    r.share.print("height error / its own sigma", " ");
    r.slope_short.print("slope over 1.25 m", "deg");
    r.slope_wide.print("slope over 2.5 m", "deg");
    r.slope_plane.print("slope, no map: as the car stands", "deg");
    std::printf("  slope ahead (4-15 m) more than 8 degrees other than under the car: %d places, seen %d %%; less than 4 degrees: %d places, false alarm %d %%\n", r.change.large,
                100 * r.change.seen / std::max(1, r.change.large), r.change.small, 100 * r.change.false_alarm / std::max(1, r.change.small));
    if (!wanted("height", r.height, {0.15, 0.30, 0.45}, "m")) std::puts("  -> heights are not good enough to be shown on this drive");
    for (int b = 0; guard && b < kBands; ++b) {
        CHECK(static_cast<double>(r.height.median(b, 0.68)) < (*guard)[static_cast<size_t>(b)]);
        const double share = static_cast<double>(r.share.median(b, 0.68));
        CHECK(share > 0.4 && share < 1.5);         // the map knows how good it is
    }
}

} // namespace

int main(int argc, char** argv) {
    const char* const folder = std::getenv("MILES_OFFROAD");
    if (!folder || !*folder) { std::puts("skipped: MILES_OFFROAD is not set"); return 0; }
    const std::string root = std::string(folder) + "/terrain";
    if (argc > 1 && !std::strcmp(argv[1], "end")) {
        // The part of the quarry that nothing was tried on. Looked at once, when everything was finished: heights 0.49 / 0.57 m (with
        // more points on the ground 0.55 / 0.71 m) at 4-8 and 8-15 m, 2.3 times the sigma of the map. So it checks nothing here: it
        // would fail. Who changes the constants because of this part has to find another one to measure with.
        drive(root, "quarry_end", nullptr);
        drive(root, "quarry_end_ground", nullptr);
        return 0;
    }
    struct Guard { const char* name; std::array<double, kBands> metres; };
    for (const Guard& g : {Guard{"hill", {0.40, 0.62, 0.63}}, Guard{"hill_ground", {0.36, 0.48, 0.76}}, Guard{"hill_odometry", {0.26, 0.34, 0.90}},
                           Guard{"quarry", {0.31, 0.48, 0.55}}, Guard{"quarry_ground", {0.18, 0.36, 1.07}}}) drive(root, g.name, &g.metres);
    return REPORT();
}
