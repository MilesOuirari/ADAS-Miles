#include "masses.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace world {
namespace {

constexpr float kPitchError = 0.0055f;     ///< Calibration and hills [rad]
constexpr float kKerb       = 0.10f, kRise = 0.015f, kMostRise = 0.3f;  ///< The ground beside a road is higher: at once, per metre, at most [m]
constexpr int   kInside     = 4;           ///< Rows beside a border that tell what is there
constexpr float kFarthest   = 50.0f;       ///< Feet further away say too little [m]
constexpr float kAcross     = 0.4f;        ///< Step of a look to the side [m]
constexpr float kWidest     = 24.0f;       ///< [m]
constexpr float kLeastWall  = 0.16f, kLeastGuess = 0.1f;         ///< Evidence on three metres that makes a wall; that guesses one
constexpr float kFullWall   = 0.8f, kFullGuess = 0.4f;           ///< And that makes it certain
constexpr float kSame       = 1.2f;        ///< Points of one wall differ less from their neighbours [m]
constexpr int   kGap        = 5;           ///< Sections without a point inside one wall
constexpr float kBent       = 0.7f;        ///< A wall that leaves its line by more is two [m]
constexpr float kWallEnd    = 0.4f;        ///< Share of the usual evidence at which a wall ends
constexpr float kShortest   = 3.0f;        ///< [m]
constexpr float kLeastTree  = 0.25f, kFullTree = 1.2f;            ///< The same for a tree, on a square of 1.2 m
constexpr float kTreesApart = 4.5f;        ///< Trees closer than this are shown as one [m]
constexpr size_t kMostTrees = 60;
constexpr double kJoinGap   = 2.5, kJoinOff = 1.6, kJoinBent = 1.2;                ///< Pieces of one wall: along it and across it [m]
constexpr float kHouseBehind = 6.0f, kTreeBehind = 2.4f;          ///< Usual distance across the road to what hides their foot [m]
constexpr float kMostBehind = 15.0f;       ///< The same along the line of sight [m]
constexpr float kDeepest    = 8.0f, kThinnest = 1.0f;            ///< Of a house: its back is never seen [m]
constexpr float kRoadSeen   = 0.55f, kSeen = 0.05f;              ///< Share of road and evidence that rule out a house
constexpr float kGuess      = 0.45f;       ///< Most confidence of a house whose foot was never seen

bool ground(Surface s) { return s <= Surface::GREEN; }
bool solid(Surface s, Solid& what) {
    switch (s) {
        case Surface::BUILDING: what = Solid::HOUSE; return true;
        case Surface::BARRIER:  what = Solid::WALL;  return true;
        case Surface::TREE:     what = Solid::BUSH;  return true;
        default:                return false;
    }
}
bool thin(Surface s) { return s == Surface::POLE || s == Surface::SIGN || s == Surface::TRAFFIC_LIGHT || s == Surface::LAMP; }

} // namespace

void enterFeet(GroundField& field, const Place& car, const SightPlane& sight, const SceneLook& look) {
    const int w = look.columns, h = look.rows;
    const float angle = std::hypot(kPitchError, 0.4f * sight.rowAngle()), lens = sight.height();
    for (int c = 0; c < w; ++c) {
        const auto at = [&](int r) { return static_cast<Surface>(look.surface[static_cast<size_t>(r * w + c)]); };
        const auto score = [&](int r) { return static_cast<float>(look.score[static_cast<size_t>(r * w + c)]) / 255.0f; };
        // How sure it is what lies on one side of a border. At the border itself two kinds share the probability,
        // which says something about its place and nothing about what is there.
        const auto sure = [&](int r, int step) {
            float best = 0;
            for (int i = r, n = 0; n < kInside && i >= 0 && i < h && (step < 0 ? at(i) == at(r) : ground(at(i))); i += step, ++n) best = std::max(best, score(i));
            return best;
        };
        // Upper end of what begins in row r; thin things in front of it do not end it.
        const auto end = [&](int r) {
            int top = r, other = 0;
            for (int i = r - 1; i >= 0 && other <= 3; --i) {
                if (at(i) == at(r)) { top = i; other = 0; }
                else if (thin(at(i))) ++other;
                else break;
            }
            return top;
        };
        // Enters it around `x` metres ahead. Its place is uncertain along the line of sight: where several looks cross is the place.
        const auto enter = [&](Solid what, float right, float x, float blur, float weight, float tall) {
            const int n = std::min(8, static_cast<int>(blur / 0.3f));
            const auto part = [n](int i) { return std::exp(-1.125f * static_cast<float>(i * i) / static_cast<float>(std::max(1, n * n))); };
            float sum = 0;
            for (int i = -n; i <= n; ++i) sum += part(i);
            for (int i = -n; i <= n; ++i) {
                const float d = x + 1.5f * blur * static_cast<float>(i) / static_cast<float>(std::max(1, n));
                double u, v;
                car.out(d, right * d, u, v);
                field.stand(what, u, v, weight * part(i) / sum, tall * d / x);
            }
        };
        const auto height = [&](int top, float x) { return lens - sight.ray(static_cast<float>(c), static_cast<float>(top) - 0.5f).down * x; };
        float road = 0;                                           // where the road ended along this column [m]
        for (int r = h - 2; r >= 0; --r) {
            if (at(r + 1) <= Surface::CROSSING && at(r) > Surface::CROSSING) {
                const float down = sight.ray(static_cast<float>(c), static_cast<float>(r) + 0.5f).down;
                if (down > lens / kFarthest) road = lens / down;
            }
            if (!ground(at(r + 1)) || ground(at(r))) continue;
            // The border lies between the middles of the two cells, nearer to the less certain one.
            const float border = static_cast<float>(r) + 0.5f + std::clamp(score(r) - score(r + 1), -0.5f, 0.5f);
            const SightPlane::Ray foot = sight.ray(static_cast<float>(c), border);
            if (foot.down <= lens / kFarthest) break;
            float x = lens / foot.down;
            if (at(r + 1) > Surface::CROSSING && road > 0)
                x = (lens - std::min(kMostRise, kKerb + kRise * std::fabs(foot.right) * std::max(0.0f, x - road))) / foot.down;
            const float share = std::min(1.0f, x * sight.columnAngle() / GroundField::kCell);
            Solid what = Solid::COUNT;
            int top = r;
            if (solid(at(r), what)) {
                top = end(r);
                float tall = height(top, x);
                const bool whole = top > 0 && (at(top - 1) == Surface::SKY || what == Solid::WALL);
                if (!whole) {
                    double u, v;
                    car.out(x, foot.right * x, u, v);
                    tall = std::max(tall, field.solid(what, u, v).tall);
                }
                const float blur = x * x * angle / lens;
                enter(what, foot.right, x, blur, share * std::min(sure(r, -1), sure(r + 1, 1)), tall);
            }
            // Above it may be seen what stands behind it.
            int i = top - 1;
            while (i > 0 && at(i) != Surface::SKY && !ground(at(i)) && at(i) != Surface::BUILDING && !(what == Solid::WALL && at(i) == Surface::TREE)) --i;
            Solid far = Solid::COUNT;
            if (i > 0 && what != Solid::HOUSE && solid(at(i), far) && at(i - 1) == at(i)) {
                const float usual = far == Solid::HOUSE ? kHouseBehind : kTreeBehind;
                const float behind = std::min(kMostBehind, usual / std::max(0.01f, std::fabs(foot.right))), d = x + behind;
                const int up = end(i);
                if (d < kFarthest) enter(far == Solid::HOUSE ? Solid::BEHIND : far, foot.right, d, 0.35f * behind, 0.4f * share * sure(i, -1), height(up, d));
                top = up;
            }
            r = top;
        }
    }
}

/// Nearest foot line on one side of a road, as straight pieces.
void Masses::walls(const GroundField& field, const std::vector<Section>& road, int side, Solid what, std::vector<Wall>& out) const {
    struct Point { double u, v; float off, weight, tall; size_t at; };
    std::vector<Point> line;
    std::vector<float> heavy;
    const auto close = [&] {
        // Seen from far, a wall seems longer than it is: its ends lie where the evidence falls off.
        heavy.clear();
        for (const Point& p : line) heavy.push_back(p.weight);
        if (!heavy.empty()) {
            std::nth_element(heavy.begin(), heavy.begin() + static_cast<long>(heavy.size() * 3 / 4), heavy.end());
            const float least = kWallEnd * heavy[heavy.size() * 3 / 4];
            while (!line.empty() && line.back().weight < least) line.pop_back();
            line.erase(line.begin(), std::find_if(line.begin(), line.end(), [least](const Point& p) { return p.weight >= least; }));
        }
        // Straight pieces: split where the line is left the most.
        std::vector<std::pair<size_t, size_t>> open;
        if (line.size() >= 3) open.push_back({0, line.size() - 1});
        while (!open.empty()) {
            const auto [a, b] = open.back();
            open.pop_back();
            double sw = 0, su = 0, sv = 0, suu = 0, suv = 0, svv = 0, tall = 0;
            for (size_t i = a; i <= b; ++i) {
                const Point& p = line[i];
                sw += p.weight; su += p.weight * p.u; sv += p.weight * p.v; tall += p.weight * p.tall;
            }
            const double mu = su / sw, mv = sv / sw;
            for (size_t i = a; i <= b; ++i) {
                const Point& p = line[i];
                suu += p.weight * (p.u - mu) * (p.u - mu); suv += p.weight * (p.u - mu) * (p.v - mv); svv += p.weight * (p.v - mv) * (p.v - mv);
            }
            const double h = 0.5 * std::atan2(2 * suv, suu - svv), cu = std::cos(h), cv = std::sin(h);
            double worst = 0;
            size_t where = a;
            for (size_t i = a; i <= b; ++i) {
                const double off = std::fabs((line[i].v - mv) * cu - (line[i].u - mu) * cv);
                if (off > worst) { worst = off; where = i; }
            }
            if (worst > kBent && b - a >= 6) {
                where = std::clamp(where, a + 3, b - 3);
                open.push_back({a, where});
                open.push_back({where, b});
                continue;
            }
            double t0 = (line[a].u - mu) * cu + (line[a].v - mv) * cv, t1 = (line[b].u - mu) * cu + (line[b].v - mv) * cv;
            // The body lies to the right of the line: along the road on its right side, against it on the left.
            if ((side > 0) != (t1 > t0)) std::swap(t0, t1);
            const float length = static_cast<float>(std::fabs(t1 - t0)) + 1;
            if (length < kShortest) continue;
            const double end = 0.5 * (t1 > t0 ? 1 : -1);
            Wall o{};
            o.kind = what == Solid::WALL ? ThingKind::BARRIER : ThingKind::BUILDING;
            o.u0 = mu + (t0 - end) * cu; o.v0 = mv + (t0 - end) * cv;
            o.u1 = mu + (t1 + end) * cu; o.v1 = mv + (t1 + end) * cv;
            o.height = static_cast<float>(tall / sw);
            o.guess = what == Solid::BEHIND;
            o.belief = static_cast<float>(std::min(o.guess ? static_cast<double>(kGuess) : 1.0, sw / static_cast<double>(b - a + 1) / (o.guess ? kFullGuess : kFullWall)));
            out.push_back(o);
        }
        line.clear();
    };
    std::vector<float> weight(static_cast<size_t>(kWidest / kAcross)), tall(weight.size());
    for (size_t i = 0; i < road.size(); ++i) {
        const Section& s = road[i];
        const Side& edge = side > 0 ? s.right : s.left;
        const size_t first = static_cast<size_t>(std::max(1.0f, edge.state == Side::EDGE ? edge.off - 1.0f : 1.5f) / kAcross);
        for (size_t k = 0; k < weight.size(); ++k) {
            weight[k] = tall[k] = 0;
            for (int d = -1; d <= 1; ++d) {
                double u, v;
                s.at.out(d, static_cast<double>(side) * kAcross * static_cast<double>(k), u, v);
                const GroundField::Standing p = field.solid(what, u, v);
                weight[k] += p.weight;
                tall[k] += p.weight * p.tall;
            }
        }
        for (size_t k = first; k + 2 < weight.size(); ++k) {
            if (weight[k] < (what == Solid::BEHIND ? kLeastGuess : kLeastWall) || weight[k] < weight[k + 1] || (k > 0 && weight[k] < weight[k - 1])) continue;
            float sum = 0, off = 0, high = 0;
            for (size_t j = k > 2 ? k - 2 : 0; j <= k + 2; ++j) { sum += weight[j]; off += weight[j] * static_cast<float>(j) * kAcross; high += tall[j]; }
            off /= sum;
            if (!line.empty() && (i - line.back().at > static_cast<size_t>(kGap) || std::fabs(off - line.back().off) > kSame * std::sqrt(static_cast<float>(i - line.back().at)))) close();
            Point p{0, 0, off, sum, high / sum, i};
            s.at.out(0, side * off, p.u, p.v);
            line.push_back(p);
            break;
        }
    }
    close();
}

/// Where road is seen there is no house: its body ends before, and a front with road right behind it was a mistake.
void Masses::clear(const GroundField& field) {
    for (Wall& w : walls_) {
        w.depth = kDeepest;
        if (w.kind != ThingKind::BUILDING) continue;
        const double length = std::hypot(w.u1 - w.u0, w.v1 - w.v0), cu = (w.u1 - w.u0) / length, cv = (w.v1 - w.v0) / length;
        const int parts = std::max(2, static_cast<int>(length));
        int wrong = 0;
        for (int i = 0; i <= parts; ++i) {
            const double at = 0.3 + (length - 0.6) * i / parts;
            for (float d = kThinnest; d < w.depth; d += 2 * GroundField::kCell) {
                const GroundField::Sample s = field.sample(w.u0 + at * cu - d * cv, w.v0 + at * cv + d * cu);
                if (s.road < kRoadSeen || s.seen < kSeen) continue;
                if (d < 2 * kThinnest) ++wrong; else w.depth = d;
                break;
            }
        }
        if (2 * wrong > parts) w.belief = 0;
        if (wrong > 0) w.depth = kThinnest;
    }
}

void Masses::join() {
    const auto length = [](const Wall& w) { return std::hypot(w.u1 - w.u0, w.v1 - w.v0); };
    std::sort(walls_.begin(), walls_.end(), [&](const Wall& a, const Wall& b) { return length(a) > length(b); });
    for (size_t i = 0; i < walls_.size(); ++i) for (size_t j = i + 1; j < walls_.size();) {
        Wall& a = walls_[i];
        const Wall& b = walls_[j];
        const double l = length(a), cu = (a.u1 - a.u0) / l, cv = (a.v1 - a.v0) / l;
        const auto along = [&](double u, double v) { return (u - a.u0) * cu + (v - a.v0) * cv; };
        const auto off = [&](double u, double v) { return std::fabs((v - a.v0) * cu - (u - a.u0) * cv); };
        const double b0 = along(b.u0, b.v0), b1 = along(b.u1, b.v1), both = std::min(b1, l) - std::max(b0, 0.0);
        if (a.kind != b.kind || a.belief < 0.2f || b.belief < 0.1f || b1 <= b0 || both < -kJoinGap ||
            off((b.u0 + b.u1) / 2, (b.v0 + b.v1) / 2) > kJoinOff + (a.guess || b.guess ? 2 : 0)) { ++j; continue; }
        if (both < 0.6 * (b1 - b0)) {
            // It goes on beyond the end of the longer one: from the outer end of one to the outer end of the other.
            const Wall old = a;
            if (b0 < 0) { a.u0 = b.u0; a.v0 = b.v0; }
            if (b1 > l) { a.u1 = b.u1; a.v1 = b.v1; }
            const double m = length(a), du = (a.u1 - a.u0) / m, dv = (a.v1 - a.v0) / m;
            const auto left = [&](double u, double v) { return std::fabs((v - a.v0) * du - (u - a.u0) * dv) > kJoinBent; };
            if (left(old.u0, old.v0) || left(old.u1, old.v1) || left(b.u0, b.v0) || left(b.u1, b.v1)) { a = old; ++j; continue; }
        }
        a.id = std::min(a.id, b.id);
        a.belief = std::max(a.belief, b.belief);
        a.depth = std::min(a.depth, b.depth);
        walls_.erase(walls_.begin() + static_cast<long>(j));
    }
}

void Masses::trees(const GroundField& field, const Place& car, std::vector<Tree>& out) const {
    for (const GroundField::Peak& p : field.peaks(Solid::BUSH, kLeastTree, kTreesApart)) {
        double x, y;
        car.in(p.u, p.v, x, y);
        if (x < -20 || std::fabs(y) > 28) continue;
        Tree t{};
        t.u = p.u;
        t.v = p.v;
        t.height = std::clamp(p.tall, 0.4f, 30.0f);
        t.belief = std::min(1.0f, p.weight / kFullTree);
        out.push_back(t);
        if (out.size() >= kMostTrees) break;
    }
}

/// How wide a tree is and where its crown begins, from the picture.
void Masses::measure(const SightPlane& sight, const SceneLook& look, const Place& car) {
    for (Tree& t : trees_) {
        double x, y;
        car.in(t.u, t.v, x, y);
        if (x < 6 || x > 40) continue;
        const float ahead = static_cast<float>(x);
        const SightPlane::Cell p = sight.at(ahead, static_cast<float>(y));
        const int c = static_cast<int>(std::lround(p.c / p.w));
        const auto run = [&](float up) {
            const int r = static_cast<int>(std::lround(p.r / p.w - up / ahead / sight.rowAngle()));
            if (r < 0 || r >= look.rows || c < 0 || c >= look.columns) return -1.0f;
            const auto tree = [&](int k) { return static_cast<Surface>(look.surface[static_cast<size_t>(r * look.columns + k)]) == Surface::TREE; };
            int a = c, b = c;
            while (a > 0 && tree(a - 1)) --a;
            while (b < look.columns - 1 && tree(b + 1)) ++b;
            if (a == 0 || b == look.columns - 1) return -1.0f;    // goes on outside the picture
            return tree(c) ? static_cast<float>(b - a + 1) * sight.columnAngle() * ahead : 0.0f;
        };
        const float wide = run(0.55f * t.height), low = run(1.2f);
        if (wide < 0.5f) continue;
        const float width = std::clamp(wide, 0.8f, 7.0f);
        t.width = t.width <= 0 ? width : t.width + 0.2f * (width - t.width);
        const float crown = t.height > 3.5f && low >= 0 && low < 0.4f * wide ? 0.35f * t.height : 0;
        t.crown += 0.2f * (crown - t.crown);
    }
}

void Masses::find(const GroundField& field, const std::vector<const std::vector<Section>*>& roads, const Place& car,
                  const SightPlane& sight, const SceneLook& look, float news, uint32_t& next_id) {
    std::vector<Wall> walls_now;
    for (const auto* road : roads) for (int side : {-1, 1}) for (Solid what : {Solid::HOUSE, Solid::WALL, Solid::BEHIND}) walls(field, *road, side, what, walls_now);
    for (Wall& w : walls_) w.met = false;
    for (Wall& n : walls_now) {
        const double length = std::hypot(n.u1 - n.u0, n.v1 - n.v0), cu = (n.u1 - n.u0) / length, cv = (n.v1 - n.v0) / length;
        Wall* best = nullptr;
        double most = -2;                                         // a gap of two metres is still the same wall
        bool known = false;
        for (Wall& w : walls_) {
            if (w.kind != n.kind) continue;
            const double du = w.u1 - w.u0, dv = w.v1 - w.v0, wide = std::hypot(du, dv);
            if ((du * cu + dv * cv) / wide < 0.85) continue;
            const double a = (w.u0 - n.u0) * cu + (w.v0 - n.v0) * cv, b = (w.u1 - n.u0) * cu + (w.v1 - n.v0) * cv;
            const double off = ((w.v0 + w.v1) / 2 - n.v0) * cu - ((w.u0 + w.u1) / 2 - n.u0) * cv;
            const double both = std::min(b, length) - std::max(a, 0.0);
            const bool guess = n.guess || w.guess;
            if (std::fabs(off) < (guess ? 4.0 : 1.8) && both > most) { most = both; best = &w; }
            known = known || (n.guess && !w.guess && std::fabs(off) < 12 && both > 0.5 * length);
        }
        if (known) continue;                                      // the real wall is there already
        if (best && best->met) {                                  // the same wall found twice: from two roads, or its foot was seen and guessed
            best->belief = std::max(best->belief, n.belief);
            continue;
        }
        if (!best) {
            n.id = next_id++;
            n.belief *= news;
            n.met = true;
            walls_.push_back(n);
            continue;
        }
        const auto go = [news](double& from, double to) { from += news * (to - from); };
        go(best->u0, n.u0); go(best->v0, n.v0); go(best->u1, n.u1); go(best->v1, n.v1);
        best->height += news * (n.height - best->height);
        best->belief += news * (n.belief - best->belief);
        best->guess = n.guess;
        best->met = true;
    }
    for (Wall& w : walls_) if (!w.met) w.belief *= 1 - 0.7f * news;
    clear(field);
    walls_.erase(std::remove_if(walls_.begin(), walls_.end(), [](const Wall& w) { return w.belief < 0.04f; }), walls_.end());
    join();

    std::vector<Tree> trees_now;
    trees(field, car, trees_now);
    for (Tree& t : trees_) t.met = false;
    for (Tree& n : trees_now) {
        Tree* best = nullptr;
        double nearest = 0.6 * kTreesApart;
        for (Tree& t : trees_) {
            const double d = std::hypot(t.u - n.u, t.v - n.v);
            if (!t.met && d < nearest) { nearest = d; best = &t; }
        }
        if (!best) {
            n.id = next_id++;
            n.belief *= news;
            n.met = true;
            trees_.push_back(n);
            continue;
        }
        best->u += news * (n.u - best->u);
        best->v += news * (n.v - best->v);
        best->height += news * (n.height - best->height);
        best->belief += news * (n.belief - best->belief);
        best->met = true;
    }
    for (Tree& t : trees_) if (!t.met) t.belief *= 1 - 0.7f * news;
    trees_.erase(std::remove_if(trees_.begin(), trees_.end(), [](const Tree& t) { return t.belief < 0.04f; }), trees_.end());
    measure(sight, look, car);
}

void Masses::publish(const Place& car, std::vector<Thing>& out) const {
    for (const Wall& w : walls_) {
        Thing o;
        o.id = w.id;
        o.kind = w.kind;
        double x0, y0, x1, y1;
        car.in(w.u0, w.v0, x0, y0);
        car.in(w.u1, w.v1, x1, y1);
        o.x = static_cast<float>((x0 + x1) / 2);
        o.y = static_cast<float>((y0 + y1) / 2);
        o.heading = static_cast<float>(std::atan2(y1 - y0, x1 - x0));
        o.width = static_cast<float>(std::hypot(x1 - x0, y1 - y0));
        o.height = std::clamp(w.height, 0.3f, 25.0f);
        o.depth = w.kind == ThingKind::BUILDING ? std::min(w.depth, std::max(4.0f, o.width)) : 0.2f;
        o.confidence = w.belief;
        out.push_back(o);
    }
    for (const Tree& t : trees_) {
        Thing o;
        o.id = t.id;
        o.kind = ThingKind::TREE;
        double x, y;
        car.in(t.u, t.v, x, y);
        o.x = static_cast<float>(x);
        o.y = static_cast<float>(y);
        o.height = t.height;
        o.width = o.depth = t.width > 0 ? t.width : std::clamp(0.6f * t.height, 1.0f, 4.0f);
        o.bottom = t.crown;
        o.confidence = t.belief;
        out.push_back(o);
    }
}

} // namespace world
} // namespace miles
