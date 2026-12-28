#include "trip_around.hpp"
#include "trip_fields.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace miles {
namespace {

constexpr int    kMostSide = 512;          ///< Rows and columns of the ground
constexpr size_t kMostThings = 250, kMostArms = 30, kMostPoints = 120;
constexpr int    kKinds = static_cast<int>(Surface::COUNT), kUnknown = static_cast<int>(Surface::OTHER);
constexpr int    kLevels = 4, kLevel = 256 / kLevels;          ///< Of GroundMap::sure
constexpr int    kSquare = 4;              ///< Cells beside each other that share a level
constexpr int    kLevelRoom = 20;          ///< A level stays until the value is this much outside of it
constexpr float  kPi = 3.14159265f;

/// The street in axes that lie still. x, y, heading of things, arms and edges are those of the axes too.
struct Shot {
    int64_t ms = 0;
    float   speed = 0, yaw_rate = 0;
    double  u = 0, v = 0, turned = 0;      ///< The own car
    bool    only_place = false;            ///< All else as in the shot before
    bool    ground = false, kept = false;  ///< kept: the ground of the shot before
    int     rows = 0, columns = 0;
    float   cell = 0.4f;
    double  corner_u = 0, corner_v = 0, along = 0;             ///< Of the ground
    std::vector<uint8_t> kind, level;      ///< Of its cells
    std::vector<Thing>   things;
    std::vector<RoadArm> arms;
    RoadEdge left, right;
};

/// Between the vehicle frame of a shot and its axes.
struct Turn {
    double u, v, h, c, s;
    explicit Turn(const Shot& o) : u(o.u), v(o.v), h(o.turned), c(std::cos(o.turned)), s(std::sin(o.turned)) {}
    template <class Real> void out(Real& x, Real& y) const {
        const double a = u + c * static_cast<double>(x) - s * static_cast<double>(y), b = v + s * static_cast<double>(x) + c * static_cast<double>(y);
        x = static_cast<Real>(a); y = static_cast<Real>(b);
    }
    template <class Real> void in(Real& x, Real& y) const {
        const double du = static_cast<double>(x) - u, dv = static_cast<double>(y) - v;
        x = static_cast<Real>(c * du + s * dv); y = static_cast<Real>(c * dv - s * du);
    }
    void out(float& heading) const { heading = std::remainder(heading + static_cast<float>(h), 2 * kPi); }
    void in(float& heading) const { heading = std::remainder(heading - static_cast<float>(h), 2 * kPi); }
    template <class Way> void all(Shot& o, Way way) const {
        for (Thing& t : o.things) { way(t.x, t.y); way(t.heading); }
        for (RoadArm& a : o.arms) { way(a.x, a.y); way(a.heading); }
        for (RoadEdge* e : {&o.left, &o.right}) for (RoadEdge::Point& p : e->points) way(p.x, p.y);
    }
};
struct Out { const Turn& t; template <class... A> void operator()(A&... a) const { t.out(a...); } };
struct In  { const Turn& t; template <class... A> void operator()(A&... a) const { t.in(a...); } };

Shot fromMap(const AroundShot& in, double from_u, double from_v) {
    const Surroundings& s = *in.around;
    Shot o;
    o.ms = in.ms;
    o.speed = in.speed;
    o.yaw_rate = in.yaw_rate;
    o.only_place = in.only_place;
    o.u = s.u - from_u;
    o.v = s.v - from_v;
    o.turned = static_cast<double>(s.turned);
    const Turn turn(o);
    if (s.ground && s.ground->rows > 0 && s.ground->columns > 0 && s.ground->rows <= kMostSide && s.ground->columns <= kMostSide &&
        s.ground->surface.size() == static_cast<size_t>(s.ground->rows) * static_cast<size_t>(s.ground->columns) && s.ground->sure.size() == s.ground->surface.size()) {
        const GroundMap& g = *s.ground;
        o.ground = true;
        o.kept = in.same_ground;
        o.rows = g.rows;
        o.columns = g.columns;
        o.cell = g.cell;
        o.corner_u = static_cast<double>(g.x);
        o.corner_v = static_cast<double>(g.y);
        turn.out(o.corner_u, o.corner_v);
        o.along = static_cast<double>(g.heading) + o.turned;
        o.kind = g.surface;
        o.level = g.sure;                  // made to levels when coded
    }
    o.things = s.things;
    o.arms = s.arms;
    o.left = s.left;
    o.right = s.right;
    if (o.things.size() > kMostThings) o.things.resize(kMostThings);
    if (o.arms.size() > kMostArms) o.arms.resize(kMostArms);
    for (RoadEdge* e : {&o.left, &o.right}) {
        if (e->points.size() > kMostPoints) e->points.resize(kMostPoints);
        e->open.resize(e->points.size(), 0);
    }
    turn.all(o, Out{turn});
    return o;
}

std::shared_ptr<const Surroundings> toMap(Shot o, uint32_t axes, uint32_t version) {
    auto s = std::make_shared<Surroundings>();
    const Turn turn(o);
    turn.all(o, In{turn});
    s->t = static_cast<double>(o.ms) / 1000.0;
    s->axes = axes;
    s->u = o.u;
    s->v = o.v;
    s->turned = static_cast<float>(o.turned);
    auto g = std::make_shared<GroundMap>();
    if (o.ground) {
        g->cell = o.cell;
        g->rows = o.rows;
        g->columns = o.columns;
        turn.in(o.corner_u, o.corner_v);
        g->x = static_cast<float>(o.corner_u);
        g->y = static_cast<float>(o.corner_v);
        g->heading = static_cast<float>(o.along - o.turned);
        g->surface = std::move(o.kind);
        g->sure = std::move(o.level);
        for (size_t i = 0; i < g->sure.size(); ++i)
            g->sure[i] = g->surface[i] == kUnknown ? uint8_t{0} : static_cast<uint8_t>(g->sure[i] * kLevel + kLevel / 2);
        g->version = version;
        s->ground = std::move(g);
    }
    s->things = std::move(o.things);
    s->arms = std::move(o.arms);
    s->left = std::move(o.left);
    s->right = std::move(o.right);
    return s;
}

/// One shot after the other, each compared with the one before.
template <class Coder>
class ShotCoder {
public:
    explicit ShotCoder(Coder& c) : c_(c), head_(c, models_[0]), ground_(c, models_[1]), thing_(c, models_[2]), arm_(c, models_[3]), edge_(c, models_[4]) {}

    void code(Shot& s) {
        head_.begin(cells_[0]);
        int64_t step = Coder::kReading ? 0 : s.ms - last_.ms;
        head_.whole(step);
        if (step < (first_ ? 0 : 1) || step > INT32_MAX) return c_.fail();
        s.ms = last_.ms + step;
        head_.number(s.speed, 0.05);
        head_.number(s.yaw_rate, 0.002);
        head_.number(s.u, 0.02, true);
        head_.number(s.v, 0.02, true);
        head_.number(s.turned, 0.0005, true);
        if (!Coder::kReading) s.only_place = s.only_place && !first_;
        head_.flag(s.only_place);
        if (s.only_place) {
            if (first_) return c_.fail();
            Shot o = last_;
            o.ms = s.ms; o.speed = s.speed; o.yaw_rate = s.yaw_rate;
            o.u = s.u; o.v = s.v; o.turned = s.turned;
            o.only_place = o.kept = true;
            s = o;
            last_ = std::move(o);
            return;
        }
        head_.flag(s.ground);
        if (s.ground) codeGround(s);
        codeThings(s.things);
        codeArms(s.arms);
        codeEdge(s.left, last_.left, 1);
        codeEdge(s.right, last_.right, 2);
        first_ = false;
        last_ = s;
    }

private:
    static size_t at(int r, int k, int columns) { return static_cast<size_t>(r) * static_cast<size_t>(columns) + static_cast<size_t>(k); }

    void codeGround(Shot& s) {
        if (!Coder::kReading) s.kept = s.kept && last_.ground;
        head_.flag(s.kept);
        if (s.kept) {
            if (!last_.ground) return c_.fail();
            s.rows = last_.rows; s.columns = last_.columns; s.cell = last_.cell;
            s.corner_u = last_.corner_u; s.corner_v = last_.corner_v; s.along = last_.along;
            s.kind = last_.kind;
            s.level = last_.level;
            return;
        }
        ground_.begin(cells_[1]);
        ground_.integer(s.rows, 1, kMostSide);
        ground_.integer(s.columns, 1, kMostSide);
        ground_.number(s.cell, 0.01);
        ground_.number(s.corner_u, 0.02);
        ground_.number(s.corner_v, 0.02);
        ground_.number(s.along, 1e-4);
        if (!(s.cell > 0) || !c_.ok()) return c_.fail();
        // The field moves by whole cells. Which cell was where in the shot before stands in the file.
        bool same = false;
        int  down = 0, right = 0;
        if (!Coder::kReading && last_.ground) {
            const double du = s.corner_u - last_.corner_u, dv = s.corner_v - last_.corner_v, c = std::cos(s.along), n = std::sin(s.along);
            const double r = (c * du + n * dv) / static_cast<double>(s.cell), k = (c * dv - n * du) / static_cast<double>(s.cell);
            same = s.rows == last_.rows && s.columns == last_.columns && s.cell == last_.cell && std::fabs(s.along - last_.along) < 1e-3 &&
                   std::fabs(r) < s.rows && std::fabs(k) < s.columns && std::hypot(r - std::round(r), k - std::round(k)) < 0.2;
            if (same) { down = static_cast<int>(std::lround(r)); right = static_cast<int>(std::lround(k)); }
        }
        ground_.flag(same);
        ground_.integer(down, -kMostSide, kMostSide);
        ground_.integer(right, -kMostSide, kMostSide);
        if (same && (!last_.ground || s.rows != last_.rows || s.columns != last_.columns)) return c_.fail();
        const size_t count = static_cast<size_t>(s.rows) * static_cast<size_t>(s.columns);
        if (Coder::kReading) { s.kind.assign(count, 0); s.level.assign(count, 0); }
        const std::vector<uint8_t>& old_kind = last_.kind;
        if (!Coder::kReading && same) calmDown(s, down, right);
        changed_.assign(static_cast<size_t>(s.columns) + 2, 0);
        for (int r = 0; r < s.rows && c_.ok(); ++r) {
            uint8_t left_changed = 0, corner_changed = 0;
            for (int k = 0; k < s.columns; ++k) {
                const size_t i = at(r, k, s.columns);
                const int west = k > 0 ? s.kind[i - 1] : kUnknown, north = r > 0 ? s.kind[i - static_cast<size_t>(s.columns)] : kUnknown;
                const int r0 = r + down, k0 = k + right;
                int kind = Coder::kReading ? 0 : std::min<int>(s.kind[i], kUnknown);
                uint8_t& above = changed_[static_cast<size_t>(k) + 1];
                bool changed = false;
                if (same && r0 >= 0 && k0 >= 0 && r0 < s.rows && k0 < s.columns) {
                    const int old = old_kind[at(r0, k0, s.columns)];
                    changed = kind != old;
                    const size_t near = static_cast<size_t>(left_changed + above + corner_changed + changed_[static_cast<size_t>(k) + 2]);
                    c_.bit(kind_changed_[old == kUnknown][near][(old != west) + (old != north)], changed);
                    if (changed) codeKind(kind, west, north, old); else kind = old;
                } else {
                    bool other = kind != west;
                    const int corner = r > 0 && k > 0 ? s.kind[i - static_cast<size_t>(s.columns) - 1] : kUnknown;
                    c_.bit(other_[west == kUnknown][(west == north) + 2 * (north == corner)], other);
                    if (other) codeKind(kind, west, north, west); else kind = west;
                }
                corner_changed = above;
                above = left_changed = changed;
                s.kind[i] = static_cast<uint8_t>(kind);
            }
        }
        codeSure(s, same, down, right);
    }

    /// Single cells that waver from look to look tell nothing: what is new must cover a few of them.
    void calmDown(Shot& s, int down, int right) {
        const std::vector<uint8_t> seen = s.kind;
        for (int r = 1; r + 1 < s.rows; ++r) for (int k = 1; k + 1 < s.columns; ++k) {
            const int r0 = r + down, k0 = k + right;
            if (r0 < 0 || k0 < 0 || r0 >= s.rows || k0 >= s.columns) continue;
            const size_t i = at(r, k, s.columns);
            const uint8_t old = last_.kind[at(r0, k0, s.columns)];
            if (seen[i] == old) continue;
            int alike = 0;
            for (int dr = -1; dr <= 1; ++dr) for (int dk = -1; dk <= 1; ++dk) alike += seen[at(r + dr, k + dk, s.columns)] == seen[i];
            const bool paint = seen[i] == static_cast<uint8_t>(Surface::MARKING) || seen[i] == static_cast<uint8_t>(Surface::CROSSING);
            if (alike < (paint ? 3 : 5)) s.kind[i] = old;      // itself included; lines are thin
        }
    }

    /// How sure the cells are changes slowly from place to place: one value for squares of them is enough.
    /// The squares lie still on the road like the cells.
    void codeSure(Shot& s, bool same, int down, int right) {
        const auto square = [](int64_t i) { return (i >= 0 ? i : i - kSquare + 1) / kSquare; };
        if (!same) moved_r_ = moved_k_ = 0;
        moved_r_ += down;
        moved_k_ += right;
        const int64_t r0 = square(moved_r_), k0 = square(moved_k_);
        const int64_t rows = square(moved_r_ + s.rows - 1) - r0 + 1, columns = square(moved_k_ + s.columns - 1) - k0 + 1;
        const size_t  count = static_cast<size_t>(rows) * static_cast<size_t>(columns);
        std::vector<uint8_t> now(count, kLevels);                // kLevels = nothing known there
        std::vector<int> sum(Coder::kReading ? 0 : count, 0), known(count, 0);
        const auto of = [&](int r, int k) { return static_cast<size_t>((square(moved_r_ + r) - r0) * columns + square(moved_k_ + k) - k0); };
        for (int r = 0; r < s.rows; ++r) for (int k = 0; k < s.columns; ++k) {
            const size_t i = at(r, k, s.columns), q = of(r, k);
            if (s.kind[i] == kUnknown) continue;
            ++known[q];
            if (!Coder::kReading) sum[q] += s.level[i];
        }
        for (int64_t r = 0; r < rows && c_.ok(); ++r) for (int64_t k = 0; k < columns; ++k) {
            const size_t q = static_cast<size_t>(r * columns + k);
            if (known[q] == 0) continue;
            const int64_t br = r + r0 - squares_r_, bk = k + k0 - squares_k_;
            const int old = same && br >= 0 && bk >= 0 && br < squares_rows_ && bk < squares_columns_ ? squares_[static_cast<size_t>(br * squares_columns_ + bk)] : kLevels;
            const int west = k > 0 ? now[q - 1] : kLevels, north = r > 0 ? now[q - static_cast<size_t>(columns)] : kLevels;
            int level = Coder::kReading ? 0 : levelOf(sum[q] / known[q], old < kLevels ? old : -1);
            tree(levels_[static_cast<size_t>(old)][static_cast<size_t>(old < kLevels ? west : north)][static_cast<size_t>(old < kLevels ? kLevels : west)], level, 2);
            now[q] = static_cast<uint8_t>(level);
        }
        if (Coder::kReading)
            for (int r = 0; r < s.rows; ++r) for (int k = 0; k < s.columns; ++k) s.level[at(r, k, s.columns)] = now[of(r, k)];
        squares_.swap(now);
        squares_r_ = r0; squares_k_ = k0;
        squares_rows_ = rows; squares_columns_ = columns;
    }

    /// Small changes of the level are not worth storing.
    static int levelOf(int sure, int old) {
        if (old >= 0 && sure >= old * kLevel - kLevelRoom && sure < (old + 1) * kLevel + kLevelRoom) return old;
        return std::clamp(sure / kLevel, 0, kLevels - 1);
    }

    /// Not `never`. Mostly what lies beside or behind it.
    void codeKind(int& kind, int west, int north, int never) {
        if (west != never) {
            bool other = kind != west;
            c_.bit(as_west_[never == kUnknown], other);
            if (!other) { kind = west; return; }
        }
        if (north != never && north != west) {
            bool other = kind != north;
            c_.bit(as_north_[never == kUnknown], other);
            if (!other) { kind = north; return; }
        }
        tree(kinds_[static_cast<size_t>(never)], kind, 4);
    }
    template <size_t N>
    void tree(std::array<BitModel, N>& m, int& v, int bits) {
        size_t node = 1;
        for (int b = bits - 1; b >= 0; --b) {
            bool one = (v >> b) & 1;
            c_.bit(m[node], one);
            node = 2 * node + one;
        }
        v = static_cast<int>(node - (size_t{1} << bits));
    }

    /// Number of entries of a list.
    void size(size_t& n, size_t most, size_t which) {
        std::vector<Cell>& cells = counts_[which];
        Fields<Coder> f(c_, count_models_[which]);
        f.begin(cells);
        int v = static_cast<int>(n);
        f.integer(v, 0, static_cast<int>(most));
        n = static_cast<size_t>(v);
    }

    /// Every thing is compared with itself in the shot before, by its number.
    void codeThings(std::vector<Thing>& things) {
        size_t n = things.size();
        size(n, kMostThings, 0);
        if (Coder::kReading) things.assign(n, Thing());
        std::vector<Memory> now(n);
        size_t expected = 0;
        for (size_t i = 0; i < n && c_.ok(); ++i) {
            Thing& o = things[i];
            size_t place = known_.size();
            if (!Coder::kReading) for (size_t k = 0; k < known_.size(); ++k) if (known_[k].id == o.id) { place = k; break; }
            bool fresh = place == known_.size();
            c_.bit(is_new_, fresh);
            if (!fresh) {
                int64_t jump = static_cast<int64_t>(place) - static_cast<int64_t>(expected);
                codeNumber(c_, jump_, jump);
                const int64_t to = static_cast<int64_t>(expected) + jump;
                if (to < 0 || to >= static_cast<int64_t>(known_.size())) return c_.fail();
                now[i].cells = known_[static_cast<size_t>(to)].cells;
                expected = static_cast<size_t>(to) + 1;
            }
            thing_.begin(now[i].cells);
            thing_.count(o.id);
            thing_.choice(o.kind, static_cast<int>(ThingKind::COUNT));
            thing_.calm(o.x, 0.1);
            thing_.calm(o.y, 0.1);
            thing_.calm(o.bottom, 0.1);
            thing_.calm(o.width, 0.1);
            thing_.calm(o.depth, 0.1);
            thing_.calm(o.height, 0.1);
            thing_.calm(o.heading, 0.04);
            thing_.calm(o.confidence, 0.1);
            thing_.choice(o.colour, static_cast<int>(LightColour::OFF) + 1);
            int arrow = o.arrow;
            thing_.integer(arrow, -1, 1);
            o.arrow = static_cast<int8_t>(arrow);
            thing_.flag(o.ours);
            now[i].id = o.id;
        }
        known_.swap(now);
    }

    void codeArms(std::vector<RoadArm>& arms) {
        size_t n = arms.size();
        size(n, kMostArms, 1);
        if (Coder::kReading) arms.assign(n, RoadArm());
        if (arm_cells_.size() < n) arm_cells_.resize(n);
        for (size_t i = 0; i < n && c_.ok(); ++i) {
            RoadArm& a = arms[i];
            arm_.begin(arm_cells_[i]);
            arm_.calm(a.x, 0.1);
            arm_.calm(a.y, 0.1);
            arm_.calm(a.heading, 0.04);
            arm_.calm(a.width, 0.1);
            arm_.calm(a.confidence, 0.1);
        }
    }

    /// A line of points goes on as it began: each one is compared with the straight on from the two before it.
    void codeEdge(RoadEdge& e, const RoadEdge& old, size_t which) {
        constexpr double kStep = 0.05;
        size_t n = e.points.size();
        size(n, kMostPoints, 1 + which);
        edge_.begin(cells_[1 + which]);
        edge_.choice(e.kind, static_cast<int>(EdgeKind::PAINTED) + 1);
        edge_.calm(e.confidence, 0.1);
        if (Coder::kReading) { e.points.assign(n, {}); e.open.assign(n, 0); }
        const auto round = [&](float v) { return std::isfinite(v) ? std::llround(std::clamp(static_cast<double>(v), -1e6, 1e6) / kStep) : 0; };
        int64_t u[2] = {old.points.empty() ? 0 : round(old.points[0].x), 0}, v[2] = {old.points.empty() ? 0 : round(old.points[0].y), 0};
        int64_t sigma = 1;
        bool    gap = true;
        for (size_t i = 0; i < n && c_.ok(); ++i) {
            RoadEdge::Point& p = e.points[i];
            const bool straight = i > 1 && !gap;
            const int64_t eu = straight ? 2 * u[0] - u[1] : u[0], ev = straight ? 2 * v[0] - v[1] : v[0];
            int64_t du = Coder::kReading ? 0 : round(p.x) - eu, dv = Coder::kReading ? 0 : round(p.y) - ev;
            codeNumber(c_, points_[straight][0], du);
            codeNumber(c_, points_[straight][1], dv);
            if (std::llabs(eu + du) > int64_t{1} << 30 || std::llabs(ev + dv) > int64_t{1} << 30) return c_.fail();
            u[1] = u[0]; v[1] = v[0];
            u[0] = eu + du; v[0] = ev + dv;
            int64_t now = Coder::kReading || !std::isfinite(p.sigma) ? 0 : std::llround(std::clamp(p.sigma, 0.0f, 20.0f) / 0.1f);
            if (!Coder::kReading && std::llabs(now - sigma) < 2) now = sigma;
            int64_t change = now - sigma;
            codeNumber(c_, sigma_, change);
            sigma = std::clamp<int64_t>(sigma + change, 0, 200);
            bool open = !Coder::kReading && e.open[i];
            c_.bit(open_, open);
            gap = open;
            if (Coder::kReading) {
                p = {static_cast<float>(static_cast<double>(u[0]) * kStep), static_cast<float>(static_cast<double>(v[0]) * kStep), 0.1f * static_cast<float>(sigma)};
                e.open[i] = open;
            }
        }
    }

    struct Memory { uint32_t id = 0; std::vector<Cell> cells; };

    Coder& c_;
    std::vector<NumberModel> models_[5], count_models_[4];
    std::vector<Cell> cells_[4], counts_[4];
    std::vector<std::vector<Cell>> arm_cells_;
    Fields<Coder> head_, ground_, thing_, arm_, edge_;
    std::vector<Memory> known_;
    BitModel    is_new_, open_, kind_changed_[2][5][3], other_[2][4], as_west_[2], as_north_[2];
    std::array<BitModel, 16> kinds_[kKinds];
    std::array<BitModel, 4>  levels_[kLevels + 1][kLevels + 1][kLevels + 1];
    std::vector<uint8_t> squares_;         ///< Levels of the last shot
    int64_t moved_r_ = 0, moved_k_ = 0, squares_r_ = 0, squares_k_ = 0, squares_rows_ = 0, squares_columns_ = 0;
    NumberModel jump_, points_[2][2], sigma_;
    std::vector<uint8_t> changed_;         ///< Per column: was the cell in the row before other than in the last shot
    Shot last_;
    bool first_ = true;
};

} // namespace

Bytes encodeAround(const std::vector<AroundShot>& shots) {
    Bytes out;
    const size_t n = std::min(shots.size(), kMaxShots + 1);
    out.push_back(static_cast<uint8_t>(n));
    if (n == 0) return out;
    const double u = shots[0].around->u, v = shots[0].around->v;
    RangeWriter w;
    ShotCoder<RangeWriter> coder(w);
    for (size_t i = 0; i < n; ++i) {
        Shot s = fromMap(shots[i], u, v);
        s.ms -= shots[0].ms;
        coder.code(s);
    }
    const Bytes coded = w.finish();
    out.insert(out.end(), coded.begin(), coded.end());
    return out;
}

std::shared_ptr<const Surroundings> seenLater(const AroundShot& shot, const AroundShot* next, Time t, float speed, float yaw_rate) {
    auto out = std::make_shared<Surroundings>(*shot.around);
    const double since = t - static_cast<double>(shot.ms) / 1000.0;
    if (!next || next->ms <= shot.ms) {
        advance(*out, 0.5f * (shot.speed + speed), 0.5f * (shot.yaw_rate + yaw_rate), static_cast<float>(since));
        out->t = t;
        return out;
    }
    // Places and speeds at both ends give a smooth way between them.
    const Surroundings &a = *shot.around, &b = *next->around;
    const double span = static_cast<double>(next->ms - shot.ms) / 1000.0, q = std::clamp(since / span, 0.0, 1.0);
    const auto between = [&](double p0, double v0, double p1, double v1) {
        return p0 + q * (v0 * span + q * (3 * (p1 - p0) - (2 * v0 + v1) * span + q * (2 * (p0 - p1) + (v0 + v1) * span)));
    };
    const double ha = static_cast<double>(a.turned), hb = static_cast<double>(b.turned), va = static_cast<double>(shot.speed), vb = static_cast<double>(next->speed);
    Shot from, to;
    from.u = a.u; from.v = a.v; from.turned = ha;
    to.u = between(a.u, va * std::cos(ha), b.u, vb * std::cos(hb));
    to.v = between(a.v, va * std::sin(ha), b.v, vb * std::sin(hb));
    to.turned = between(ha, static_cast<double>(shot.yaw_rate), hb, static_cast<double>(next->yaw_rate));
    const Turn before(from), now(to);
    const auto place = [&](float& x, float& y) { double u = static_cast<double>(x), v = static_cast<double>(y); before.out(u, v); now.in(u, v); x = static_cast<float>(u); y = static_cast<float>(v); };
    const auto direction = [&](float& h) { before.out(h); now.in(h); };
    if (out->ground) {
        auto g = std::make_shared<GroundMap>(*out->ground);
        place(g->x, g->y);
        direction(g->heading);
        out->ground = std::move(g);
    }
    for (Thing& o : out->things) { place(o.x, o.y); direction(o.heading); }
    for (RoadArm& o : out->arms) { place(o.x, o.y); direction(o.heading); }
    for (RoadEdge* e : {&out->left, &out->right}) for (RoadEdge::Point& p : e->points) place(p.x, p.y);
    out->t = t;
    out->u = to.u; out->v = to.v; out->turned = static_cast<float>(to.turned);
    return out;
}

bool copyAround(const Bytes& content, const ChunkHead& head, int64_t begin, int64_t end, Bytes& out, uint32_t& first, uint32_t& last) {
    if (content.empty() || content[0] < 1 || content[0] > kMaxShots + 1) return false;
    RangeReader r(content.data() + 1, content.size() - 1);
    ShotCoder<RangeReader> reader(r);
    RangeWriter w;
    ShotCoder<RangeWriter> writer(w);
    int64_t kept = 0, zero = 0;
    for (int i = 0; i < content[0]; ++i) {
        Shot s;
        reader.code(s);
        if (!r.ok()) return false;
        const int64_t ms = s.ms + head.begin;
        if (ms < begin || ms > end) continue;
        if (kept++ == 0) zero = ms;
        first = static_cast<uint32_t>(zero - begin);
        last = static_cast<uint32_t>(ms - begin);
        s.ms = ms - zero;
        for (uint8_t& l : s.level) l = static_cast<uint8_t>(l * kLevel + kLevel / 2);
        writer.code(s);
    }
    if (!r.complete() || kept == 0) return false;
    out.assign(1, static_cast<uint8_t>(kept));
    const Bytes coded = w.finish();
    out.insert(out.end(), coded.begin(), coded.end());
    return true;
}

struct AroundPlayer::Impl {
    Impl(Bytes bytes, const ChunkHead& h)
        : content(std::move(bytes)), head(h), left(content.empty() ? 0 : content[0]),
          reader(content.data() + std::min<size_t>(1, content.size()), content.size() - std::min<size_t>(1, content.size())), coder(reader), axes(newGroundVersion()) {
        if (left < 1 || left > kMaxShots + 1) left = 0;
    }
    Bytes       content;
    ChunkHead   head;
    size_t      left;                      ///< Shots that were not decoded yet
    RangeReader reader;
    ShotCoder<RangeReader> coder;
    uint32_t    axes, version = 0;
    AroundShot  now, next;                 ///< `now` is null before the first one
    bool        waiting = false;           ///< `next` is decoded but not reached

    bool decode() {
        if (left == 0) return false;
        --left;
        Shot s;
        coder.code(s);
        // The first and the last shot must be where the head of the chunk says.
        if (!reader.ok() || (left == 0 && (!reader.complete() || s.ms + head.begin != head.end))) { left = 0; return false; }
        s.ms += head.begin;
        next.ms = s.ms;
        if (!s.kept) version = newGroundVersion();
        next.same_ground = s.kept;
        next.only_place = s.only_place;
        next.speed = s.speed;
        next.yaw_rate = s.yaw_rate;
        next.around = toMap(std::move(s), axes, version);
        return waiting = true;
    }
};

AroundPlayer::AroundPlayer() = default;
AroundPlayer::~AroundPlayer() = default;
void AroundPlayer::close() { impl_.reset(); }
void AroundPlayer::open(Bytes content, const ChunkHead& head) { impl_ = std::make_unique<Impl>(std::move(content), head); }

const AroundShot* AroundPlayer::following() const { return impl_ && impl_->waiting ? &impl_->next : nullptr; }

const AroundShot* AroundPlayer::at(int64_t ms) {
    if (!impl_) return nullptr;
    if (impl_->now.around && ms < impl_->now.ms) {             // back: from the beginning
        const ChunkHead head = impl_->head;
        open(Bytes(std::move(impl_->content)), head);
    }
    Impl& p = *impl_;
    while (p.waiting || p.decode()) {
        if (p.next.ms > ms) break;
        p.now = std::move(p.next);
        p.waiting = false;
    }
    return p.now.around ? &p.now : nullptr;
}

} // namespace miles
