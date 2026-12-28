#include "road_shape.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace world {
namespace {

constexpr float kStep       = 1.0f;        ///< Between two cross-sections [m]
constexpr float kAcross     = 0.2f;        ///< Between two samples of one [m]
constexpr float kWidest     = 22.0f;       ///< Looked at to each side [m]
constexpr float kBeside     = 0.8f;        ///< This much of something else ends the road; less is a crack in the look [m]
constexpr float kSeen       = 0.05f;       ///< Evidence from which a place counts as seen
constexpr float kHole       = 6.0f;        ///< Unseen ground wider than this is not bridged [m]
constexpr float kBack       = 8.0f;        ///< The direction comes from the edges of the last metres [m]
constexpr float kJump       = 0.8f;        ///< Between two neighbouring cross-sections; more is a corner [m]
constexpr float kAngleError = 0.0065f;     ///< Pitch, hills and rows of the label field [rad]
constexpr float kCrossfall  = 0.018f;      ///< Roads fall to the side; how much that differs from the usual [rad]
constexpr float kLeastWay   = 3.0f;        ///< Road must be missing for this long before it has ended [m]
constexpr float kBlindWay   = 9.0f;        ///< Unseen ground ahead for this long ends the walk [m]
constexpr float kNearBlind  = 7.0f;        ///< At the start the ground lies hidden below the bonnet [m]

constexpr float kDeeper     = 2.8f;        ///< An edge this much further out is a mouth, a bus stop is not as deep [m]
constexpr float kLeastDepth = 5.0f;        ///< The walk into it must get this far; it is found if about 9 m of it are seen [m]
constexpr float kNarrowest  = 2.6f, kBroadest = 20.0f;            ///< Width of a side road [m]
constexpr float kNarrowRoad = 3.6f;        ///< Below this it is a driveway unless it is seen further
constexpr float kLongWay    = 10.0f;       ///< [m]
constexpr double kOurWay    = 0.6;         ///< What leads on in our direction is no side road either [rad]
constexpr double kSlanted   = 0.87;        ///< A side road leaves within this angle of straight to the side; the rest is our own road that widens [rad]

double wrap(double a) { return std::remainder(a, 2 * 3.14159265358979); }

} // namespace

/// Goes outwards until something else than road lies there for good.
Side RoadWalk::look(const Place& at, int side) const {
    Side out;
    float road = -1, other = -1, hidden = 0, before = 1, beside_at = 0;
    const double cu = -std::sin(at.h) * side, cv = std::cos(at.h) * side;
    for (float t = 0; t < kWidest; t += kAcross) {
        const GroundField::Sample s = field_->sample(at.u + t * cu, at.v + t * cv);
        if (s.seen < kSeen) {
            hidden += kAcross;
            if (road >= 0 && hidden > kHole) break;
            if (other >= 0) other += kAcross;              // what is not seen does not make it wider
            continue;
        }
        if (s.road > 0.5f) {
            if (other >= 0 && t - other > kBeside) break;
            road = t;
            other = -1;
            hidden = 0;
        } else {
            if (other < 0) {
                // Between two samples the border lies where the share is one half.
                other = hidden > 0 || road < 0 ? t : t - kAcross * std::clamp((0.5f - s.road) / std::max(0.05f, before - s.road), 0.0f, 1.0f);
                beside_at = t;
            }
            if (t - other > kBeside) break;
        }
        before = s.road;
    }
    if (road < 0) return out;
    out.off = road;
    double x, y;
    car_.in(at.u + road * cu, at.v + road * cv, x, y);
    const float range = static_cast<float>(std::hypot(x, y)), slant = range > 1 ? static_cast<float>(std::fabs(std::sin(std::atan2(y, x) - wrap(at.h - car_.h)))) : 0;
    const float exact = std::hypot(0.12f, 0.5f * kAngleError * range) + kAngleError * range * range / lens_ * slant * (x > 0 ? 1.0f : 0.0f) +
                        kCrossfall / lens_ * road * road;
    if (other < 0) {
        // Road up to parked cars: they are the limit as long as they stand there.
        for (const Cover& c : *covers_) {
            double ahead, right;
            at.in(c.u, c.v, ahead, right);
            const float o = static_cast<float>(right) * static_cast<float>(side);
            if (c.standing && std::fabs(ahead) < c.reach + 1 && o > road - 0.5f && o < road + 2.5f) {
                out.state = Side::EDGE;
                out.parked = true;
                out.sigma = exact + 0.3f;
            }
        }
        return out;
    }
    const float gap = std::max(0.0f, other - road - kAcross);
    out.state = Side::EDGE;
    if (gap > 0.5f) {
        bool parked = false, moving = false;
        for (const Cover& c : *covers_) {
            double ahead, right;
            at.in(c.u, c.v, ahead, right);
            const float o = static_cast<float>(right) * static_cast<float>(side);
            if (std::fabs(ahead) > c.reach + 1 || o < road - 0.5f || o > other + 0.5f) continue;
            (c.standing ? parked : moving) = true;
        }
        out.parked = parked && !moving;
        out.off = out.parked ? road : (road + other) / 2;
        out.sigma = exact + (out.parked ? 0.3f : gap / 3.5f);
    } else {
        out.off = other;
        out.sigma = exact;
    }
    const float t = std::max(beside_at, other) + 0.3f;
    out.beside = field_->kind(at.u + t * cu, at.v + t * cv);
    return out;
}

void RoadWalk::go(const GroundField& field, const std::vector<Place>& before, const Place& start, float length, float bend,
                  const std::vector<Cover>& covers, const Place& car, float lens) {
    field_ = &field;
    covers_ = &covers;
    car_ = car;
    lens_ = lens;
    sections_.clear();
    way_ = 0;
    ends_ = false;
    for (const Place& p : before) {
        double x, y;
        start.in(p.u, p.v, x, y);
        if (x > -0.5) continue;
        sections_.push_back({p, static_cast<float>(-std::hypot(x, y)), true, look(p, -1), look(p, +1)});
    }

    Place at = start;
    // Direction and curvature with their uncertainty, corrected by the edges on both sides.
    double curve = bend, phh = 0.08 * 0.08, phk = 0, pkk = 0.012 * 0.012;
    float keep[2] = {-1, -1};                              // distance to the edges that the walk holds
    float off_road = 0, blind = 0;
    for (float way = 0; way <= length; way += kStep) {
        Section s;
        s.at = at;
        s.way = way;
        const GroundField::Sample here = field.sample(at.u, at.v);
        s.road = here.seen > kSeen && here.road > 0.5f;
        s.left = look(at, -1);
        s.right = look(at, +1);
        sections_.push_back(s);
        const bool any = s.left.state == Side::EDGE || s.right.state == Side::EDGE;
        if (s.road || (here.seen < kSeen && any)) { off_road = blind = 0; way_ = way; }
        else if (here.seen < kSeen) blind += kStep;
        else off_road += kStep;
        if (off_road >= kLeastWay) { ends_ = true; break; }
        if (blind >= (way < kNearBlind ? kNearBlind : kBlindWay)) break;

        for (int side = 0; side < 2; ++side) {
            // Straight line through the last edge points of this side.
            double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
            float last = -1, first_x = 0;
            for (size_t i = sections_.size(); i-- > 0 && sections_[i].way > way - kBack;) {
                const Section& e = sections_[i];
                const Side& o = side ? e.right : e.left;
                if (o.state != Side::EDGE) { if (last < 0) break; continue; }
                if (last >= 0 && std::fabs(o.off - last) > kJump) break;
                last = o.off;
                double u, v, x, y;
                e.at.out(0, side ? o.off : -o.off, u, v);
                at.in(u, v, x, y);
                const double w = 1 / (o.sigma * o.sigma);
                sw += w; sx += w * x; sy += w * y; sxx += w * x * x; sxy += w * x * y;
                first_x = static_cast<float>(x);
            }
            if (first_x > -3) continue;
            const double spread = sxx - sx * sx / sw, slope = (sxy - sx * sy / sw) / spread, back = -sx / sw;
            // Errors of neighbouring points belong together, so all of them count like three.
            const double noise = static_cast<double>(sections_.size() > 3 ? kBack / 3 : 1) / spread + 0.02 * 0.02;
            // Measured is the direction `back` metres ago: h - curve * back.
            const double miss = std::clamp(std::atan(slope) + curve * back, -0.3, 0.3);
            const double hh = phh - back * phk, hk = phk - back * pkk, total = hh - back * hk + noise;
            const double gh = hh / total, gk = hk / total;
            at.h += gh * miss;
            curve = std::clamp(curve + gk * miss, -0.12, 0.12);
            phh -= gh * hh; phk -= gh * hk; pkk -= gk * hk;
        }
        // Stay where we are between the edges.
        double aside = 0;
        int n = 0;
        for (int side = 0; side < 2; ++side) {
            const Side& o = side ? s.right : s.left;
            if (o.state != Side::EDGE) continue;
            float& k = keep[side];
            if (k < 0 || std::fabs(o.off - k) > 1.5f) { k = k < 0 ? o.off : k + std::clamp(o.off - k, -0.3f, 0.3f); continue; }
            aside += (side ? 1 : -1) * (o.off - k);
            k += 0.1f * (o.off - k);
            ++n;
        }
        const double shift = n ? std::clamp(0.4 * aside / n, -0.3, 0.3) : 0;
        Place next = at;
        at.out(kStep, shift, next.u, next.v);
        next.h = at.h + curve * kStep;
        phh += 2 * kStep * phk + kStep * kStep * pkk + 0.01 * 0.01;
        phk += kStep * pkk;
        pkk += 0.003 * 0.003;
        at = next;
    }
}

std::vector<Mouth> findMouths(const GroundField& field, std::vector<Section>& road, bool ends, const std::vector<Cover>& covers,
                              const Place& car, float lens, std::vector<std::vector<Section>>& ways) {
    std::vector<Mouth> out;
    const size_t n = road.size();
    std::vector<float> usual(n), near;
    std::vector<char>  deep(n);
    for (int side = 0; side < 2; ++side) {
        const auto of = [&](size_t i) -> Side& { return side ? road[i].right : road[i].left; };
        // Where the edge usually is: most of the road, not its mouths.
        for (size_t i = 0; i < n; ++i) {
            near.clear();
            for (size_t j = i > 15 ? i - 15 : 0; j < std::min(n, i + 16); ++j) if (of(j).state == Side::EDGE) near.push_back(of(j).off);
            usual[i] = -1;
            if (near.size() < 4) continue;
            const auto q = near.begin() + static_cast<long>(near.size() * 3 / 10);
            std::nth_element(near.begin(), q, near.end());
            usual[i] = *q;
        }
        for (size_t i = 0; i < n; ++i) deep[i] = usual[i] >= 0 && of(i).off > usual[i] + kDeeper;
        for (size_t i = 0; i < n; ++i) {
            if (!deep[i]) continue;
            size_t e = i;
            for (size_t j = i; j < n && j <= e + 3; ++j) if (deep[j]) e = j;
            const size_t b = i;
            i = e;
            // The corners: the last places before and after where the edge is where it should be.
            const auto fits = [&](size_t j) { return of(j).state == Side::EDGE && usual[j] >= 0 && std::fabs(of(j).off - usual[j]) < 0.8f; };
            size_t c0 = b, c1 = e;
            bool before = false, after = false;
            for (size_t j = b; j-- > 0 && j + 9 > b;) if (fits(j)) { c0 = j; before = true; break; }
            for (size_t j = e + 1; j < n && j < e + 9; ++j) if (fits(j)) { c1 = j; after = true; break; }
            const bool front = !after && ends && e + 6 >= n;                         // our road ends here
            if (!before && !after) continue;
            const float line = before && after ? (of(c0).off + of(c1).off) / 2 : of(before ? c0 : c1).off;
            const size_t mid = (b + e) / 2;

            // The direction in which most road is seen.
            Place start;
            road[mid].at.out(0, (side ? 1 : -1) * line, start.u, start.v);
            float best = 0;
            const double straight = road[mid].at.h + (side ? 1 : -1) * 1.5707963;
            for (int a = -5; a <= 5; ++a) {
                const double h = straight + 0.16 * a, cu = std::cos(h), cv = std::sin(h);
                float sum = 0;
                for (float t = 1; t < 14; t += 0.5f) {
                    const GroundField::Sample s = field.sample(start.u + t * cu, start.v + t * cv);
                    if (s.seen > kSeen) sum += s.road > 0.5f ? 1.0f : -1.0f;
                }
                sum -= 0.3f * static_cast<float>(std::abs(a));
                if (sum > best) { best = sum; start.h = h; }
            }
            if (best < 6) continue;
            RoadWalk walk;
            walk.go(field, {}, start, 16, 0, covers, car, lens);
            std::vector<float> widths;
            float seen = 0;
            Place there = start;
            for (const Section& s : walk.sections()) {
                if (s.way > walk.way() || s.way < 2) continue;
                seen += std::min(1.0f, field.sample(s.at.u, s.at.v).seen / 0.3f);
                if (s.way < 7) there = s.at;
                if (s.left.state == Side::EDGE && s.right.state == Side::EDGE) widths.push_back(s.left.off + s.right.off);
            }
            if (walk.way() < kLeastDepth || widths.size() < 2) continue;
            std::nth_element(widths.begin(), widths.begin() + static_cast<long>(widths.size() / 2), widths.end());
            const float width = widths[widths.size() / 2];
            if (width < kNarrowest || width > kBroadest || (width < kNarrowRoad && walk.way() < kLongWay)) continue;
            Mouth m;
            m.u = start.u;
            m.v = start.v;
            m.h = static_cast<float>(std::atan2(there.v - start.v, there.u - start.u));
            if (std::fabs(wrap(m.h - straight)) > kSlanted || std::fabs(wrap(m.h - car.h)) < kOurWay) continue;
            m.width = width;
            m.depth = walk.way();
            m.confidence = std::min(1.0f, seen / 8) * (before && (after || front) ? 1.0f : 0.6f) * std::min(1.0f, static_cast<float>(widths.size()) / 5);
            out.push_back(m);
            ways.push_back(walk.sections());
            for (size_t j = c0 + 1; j < c1 || j <= e; ++j) of(j).state = Side::OPEN;
        }
    }
    return out;
}

} // namespace world
} // namespace miles
