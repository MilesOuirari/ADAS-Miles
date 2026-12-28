#include "ground_field.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace miles {
namespace world {
namespace {

constexpr float kAngleError  = 0.0055f;    ///< Pitch and hills together, as measured for the tracker [rad]
constexpr float kSharp       = 0.5f;       ///< Looks that place a point this well count fully [m]
constexpr float kFull        = 3.0f;       ///< Most evidence a cell keeps, in full looks
constexpr float kNearest     = 1.5f;       ///< Closer than this is the own bonnet [m]
constexpr float kBlocked     = 0.25f;      ///< A look that ends before the ground takes this share of its weight away
constexpr float kFree        = 0.3f;       ///< Share that seen ground takes from what seemed to stand there
constexpr float kForgetWay   = 150;        ///< The own movement is not exact: old evidence fades over this way [m],
constexpr float kForgetTime  = 120;        ///< and slowly also at standstill [s]
constexpr double kTurnLimit  = 0.26;       ///< Angle between car and field from which it is laid anew [rad]
constexpr float kDoubt       = 0.25f;      ///< Evidence that counts as half known
constexpr float kLeastSure   = 0.35f;      ///< Below this a cell is shown as not known
constexpr float kMarked      = 0.35f;      ///< Share of a cell that makes it a marking or crossing
constexpr float kPainted     = 1.4f;       ///< Evidence from which paint can be told from road: only from near

bool ground(uint8_t s) { return s < GroundField::kGround; }
bool standing(uint8_t s) {
    const Surface k = static_cast<Surface>(s);
    return k == Surface::TREE || k == Surface::BUILDING || k == Surface::BARRIER || k == Surface::SKY;
}

} // namespace

void Place::out(double x, double y, double& mu, double& mv) const {
    const double c = std::cos(h), s = std::sin(h);
    mu = u + x * c - y * s;
    mv = v + x * s + y * c;
}

void Place::in(double mu, double mv, double& x, double& y) const {
    const double c = std::cos(h), s = std::sin(h), du = mu - u, dv = mv - v;
    x = du * c + dv * s;
    y = dv * c - du * s;
}

void GroundField::reset() {
    cells_.assign(static_cast<size_t>(kRows * kColumns), Cell{});
    road_.assign(cells_.size(), 0.0f);
    seen_.assign(cells_.size(), 0.0f);
    laid_ = false;
    version_ = newGroundVersion();
}

GroundField::Point GroundField::toCells(double u, double v) const {
    const double du = u - corner_.u, dv = v - corner_.v;
    return {static_cast<float>((du * cos_ + dv * sin_) / kCell - 0.5), static_cast<float>((dv * cos_ - du * sin_) / kCell - 0.5)};
}

void GroundField::follow(const Place& car, float way, float seconds) {
    if (!laid_) {
        corner_.h = car.h;
        car.out(-kBehind * kCell, -0.5 * kColumns * kCell, corner_.u, corner_.v);
        cos_ = std::cos(corner_.h);
        sin_ = std::sin(corner_.h);
        laid_ = true;
        return;
    }
    const float keep = std::exp(-way / kForgetWay - seconds / kForgetTime);
    for (Cell& c : cells_) {
        for (float& e : c.ground) e *= keep;
        for (float& e : c.solid) e *= keep;
        for (float& e : c.tall) e *= keep;
    }
    if (std::fabs(car.h - corner_.h) > kTurnLimit) { turn(car); return; }
    const Point p = toCells(car.u, car.v);
    shift(static_cast<int>(std::floor(p.r)) - kBehind, static_cast<int>(std::lround(p.c)) - kColumns / 2);
}

/// Moves the field by whole cells: contents stay where they are on the road.
void GroundField::shift(int rows, int columns) {
    if (rows == 0 && columns == 0) return;
    corner_.u += kCell * (rows * cos_ - columns * sin_);
    corner_.v += kCell * (rows * sin_ + columns * cos_);
    version_ = newGroundVersion();
    if (std::abs(rows) >= kRows || std::abs(columns) >= kColumns) {
        std::fill(cells_.begin(), cells_.end(), Cell{});
        return;
    }
    spare_.assign(cells_.size(), Cell{});
    const int first = std::max(0, -columns), last = std::min(kColumns, kColumns - columns);
    for (int r = std::max(0, -rows); r < std::min(kRows, kRows - rows); ++r)
        std::copy(cells_.begin() + static_cast<long>(index(r + rows, first + columns)),
                  cells_.begin() + static_cast<long>(index(r + rows, last + columns - 1)) + 1,
                  spare_.begin() + static_cast<long>(index(r, first)));
    cells_.swap(spare_);
}

/// Lays the field along the car and carries the evidence over, blurred by at most half a cell.
void GroundField::turn(const Place& car) {
    const Place old = corner_;
    const double c = cos_, s = sin_;
    laid_ = false;
    follow(car, 0, 0);
    spare_.assign(cells_.size(), Cell{});
    for (int r = 0; r < kRows; ++r) for (int k = 0; k < kColumns; ++k) {
        const double u = corner_.u + kCell * ((r + 0.5) * cos_ - (k + 0.5) * sin_), v = corner_.v + kCell * ((r + 0.5) * sin_ + (k + 0.5) * cos_);
        const double du = u - old.u, dv = v - old.v;
        const float fr = static_cast<float>((du * c + dv * s) / kCell - 0.5), fc = static_cast<float>((dv * c - du * s) / kCell - 0.5);
        const int r0 = static_cast<int>(std::floor(fr)), c0 = static_cast<int>(std::floor(fc));
        if (r0 < -1 || c0 < -1 || r0 >= kRows || c0 >= kColumns) continue;
        const float ar = fr - static_cast<float>(r0), ac = fc - static_cast<float>(c0);
        Cell& to = spare_[index(r, k)];
        for (int i = 0; i < 4; ++i) {
            const int rr = r0 + (i >> 1), cc = c0 + (i & 1);
            const float w = ((i >> 1) ? ar : 1 - ar) * ((i & 1) ? ac : 1 - ac);
            if (!inside(rr, cc) || w <= 0) continue;
            const Cell& from = cells_[index(rr, cc)];
            for (size_t j = 0; j < to.ground.size(); ++j) to.ground[j] += w * from.ground[j];
            for (size_t j = 0; j < to.solid.size(); ++j) { to.solid[j] += w * from.solid[j]; to.tall[j] += w * from.tall[j]; }
        }
    }
    cells_.swap(spare_);
    version_ = newGroundVersion();
}

void GroundField::enter(const Place& car, const SightPlane& sight, const SceneLook& look) {
    // How far a point on the ground may be off, per square metre of distance.
    const float angle = std::hypot(kAngleError, 0.3f * sight.rowAngle()), smear = angle / (sight.height() * kSharp);
    const float last_c = static_cast<float>(look.columns) - 0.5f, last_r = static_cast<float>(look.rows) - 0.5f;
    double x0, y0, x1, y1;
    car.in(corner_.u, corner_.v, x0, y0);
    car.in(corner_.u - kCell * sin_, corner_.v + kCell * cos_, x1, y1);
    const float ax = static_cast<float>(x1 - x0), ay = static_cast<float>(y1 - y0);         // one column to the right,
    const float bx = ay, by = -ax;                                                        // one row ahead
    const SightPlane::Cell step = sight.step(ax, ay);
    for (int r = 0; r < kRows; ++r) {
        const float fr = static_cast<float>(r) + 0.5f;
        SightPlane::Cell p = sight.at(static_cast<float>(x0) + fr * bx + 0.5f * ax, static_cast<float>(y0) + fr * by + 0.5f * ay);
        Cell* cell = &cells_[index(r, 0)];
        for (int c = 0; c < kColumns; ++c, ++cell, p.c += step.c, p.r += step.r, p.w += step.w) {
            if (p.w < kNearest || p.w > kFarthest) continue;
            const float inverse = 1 / p.w, col = p.c * inverse, row = p.r * inverse;
            if (!(col > -0.5f && row > -0.5f && col < last_c && row < last_r)) continue;
            const float fc = std::floor(col), frow = std::floor(row), ac = col - fc, ar = row - frow;
            const int c0 = static_cast<int>(fc), r0 = static_cast<int>(frow);
            std::array<float, kGround> add{};
            float flat = 0, blocked = 0;
            for (int i = 0; i < 4; ++i) {
                const float w = ((i >> 1) ? ar : 1 - ar) * ((i & 1) ? ac : 1 - ac);
                const int cc = std::clamp(c0 + (i & 1), 0, look.columns - 1), rr = std::clamp(r0 + (i >> 1), 0, look.rows - 1);
                const size_t at = static_cast<size_t>(rr * look.columns + cc);
                const uint8_t s = look.surface[at];
                const float   q = w * static_cast<float>(look.score[at]) / 255.0f;
                if (ground(s)) { add[s] += q; flat += q; }
                else if (standing(s)) blocked += q;
            }
            const float blur = p.w * p.w * smear, weight = 1 / std::sqrt(1 + blur * blur);
            float before = 0;
            for (const float e : cell->ground) before += e;
            // Many looks from far are wrong in the same way: together they never tell as much as a near one.
            const float most = kFull * std::sqrt(weight), part = before > most ? most / before : 1.0f, now = part * weight * flat;
            const float full = std::max(most, before), keep = std::min(1.0f - kBlocked * part * weight * blocked, (full - now) / std::max(full - now, before));
            for (size_t j = 0; j < add.size(); ++j) cell->ground[j] = cell->ground[j] * keep + part * weight * add[j];
            // Where the ground is seen nothing can stand.
            const float free = 1 - kFree * weight * flat;
            for (size_t j = 0; j < cell->solid.size(); ++j) { cell->solid[j] *= free; cell->tall[j] *= free; }
        }
    }
    version_ = newGroundVersion();
}

void GroundField::stand(Solid what, double u, double v, float weight, float tall) {
    const Point p = toCells(u, v);
    const int r0 = static_cast<int>(std::floor(p.r)), c0 = static_cast<int>(std::floor(p.c));
    const float ar = p.r - static_cast<float>(r0), ac = p.c - static_cast<float>(c0);
    const size_t k = static_cast<size_t>(what);
    for (int i = 0; i < 4; ++i) {
        const int r = r0 + (i >> 1), c = c0 + (i & 1);
        if (!inside(r, c)) continue;
        const float w = weight * ((i >> 1) ? ar : 1 - ar) * ((i & 1) ? ac : 1 - ac);
        Cell& cell = cells_[index(r, c)];
        const float keep = (kFull - w) / std::max(kFull - w, cell.solid[k]);
        cell.solid[k] = cell.solid[k] * keep + w;
        cell.tall[k] = cell.tall[k] * keep + w * tall;
    }
}

void GroundField::settle() {
    for (size_t i = 0; i < cells_.size(); ++i) {
        const auto& g = cells_[i].ground;
        road_[i] = g[0] + g[1] + g[2];                            // ROAD, MARKING, CROSSING
        seen_[i] = road_[i] + g[3] + g[4] + g[5];
    }
}

GroundField::Sample GroundField::sample(double u, double v) const {
    const Point p = toCells(u, v);
    const int r0 = static_cast<int>(std::floor(p.r)), c0 = static_cast<int>(std::floor(p.c));
    if (r0 < 0 || c0 < 0 || r0 >= kRows - 1 || c0 >= kColumns - 1) return {0, 0};
    const float ar = p.r - static_cast<float>(r0), ac = p.c - static_cast<float>(c0);
    const size_t i = index(r0, c0), j = i + kColumns;
    const float w[4] = {(1 - ar) * (1 - ac), (1 - ar) * ac, ar * (1 - ac), ar * ac};
    const float road = w[0] * road_[i] + w[1] * road_[i + 1] + w[2] * road_[j] + w[3] * road_[j + 1];
    const float seen = w[0] * seen_[i] + w[1] * seen_[i + 1] + w[2] * seen_[j] + w[3] * seen_[j + 1];
    return {seen > 1e-4f ? road / seen : 0, seen};
}

Surface GroundField::kind(double u, double v) const {
    const Point p = toCells(u, v);
    const int r = static_cast<int>(std::lround(p.r)), c = static_cast<int>(std::lround(p.c));
    if (!inside(r, c)) return Surface::OTHER;
    const auto& g = cells_[index(r, c)].ground;
    const auto best = std::max_element(g.begin(), g.end());
    return *best > kDoubt ? static_cast<Surface>(best - g.begin()) : Surface::OTHER;
}

GroundField::Standing GroundField::solid(Solid what, double u, double v) const {
    const Point p = toCells(u, v);
    const int r = static_cast<int>(std::lround(p.r)), c = static_cast<int>(std::lround(p.c));
    if (!inside(r, c)) return {0, 0};
    const Cell& cell = cells_[index(r, c)];
    const size_t k = static_cast<size_t>(what);
    return {cell.solid[k], cell.solid[k] > 1e-4f ? cell.tall[k] / cell.solid[k] : 0};
}

std::vector<GroundField::Peak> GroundField::peaks(Solid what, float least, float apart) const {
    std::vector<Peak> all, out;
    const size_t k = static_cast<size_t>(what);
    for (int r = 1; r < kRows - 1; ++r) for (int c = 1; c < kColumns - 1; ++c) {
        const float here = cells_[index(r, c)].solid[k];
        if (here < least / 9) continue;
        float sum = 0, tall = 0, rows = 0, columns = 0;
        for (int i = -1; i <= 1; ++i) for (int j = -1; j <= 1; ++j) {
            const Cell& n = cells_[index(r + i, c + j)];
            sum += n.solid[k];
            tall += n.tall[k];
            rows += n.solid[k] * static_cast<float>(i);
            columns += n.solid[k] * static_cast<float>(j);
        }
        if (sum < least) continue;
        const double fr = (r + 0.5 + rows / sum) * kCell, fc = (c + 0.5 + columns / sum) * kCell;
        all.push_back({corner_.u + fr * cos_ - fc * sin_, corner_.v + fr * sin_ + fc * cos_, sum, tall / sum});
    }
    std::sort(all.begin(), all.end(), [](const Peak& a, const Peak& b) { return a.weight > b.weight; });
    for (const Peak& p : all) {
        const bool free = std::none_of(out.begin(), out.end(), [&](const Peak& o) { return std::hypot(o.u - p.u, o.v - p.v) < apart; });
        if (free) out.push_back(p);
    }
    return out;
}

void GroundField::place(const Place& car, GroundMap& out) const {
    double x, y;
    car.in(corner_.u, corner_.v, x, y);
    out.x = static_cast<float>(x);
    out.y = static_cast<float>(y);
    out.heading = static_cast<float>(corner_.h - car.h);
}

void GroundField::draw(GroundMap& out) const {
    out.cell = kCell;
    out.rows = kRows;
    out.columns = kColumns;
    out.version = version_;
    out.surface.resize(cells_.size());
    out.sure.resize(cells_.size());
    for (size_t i = 0; i < cells_.size(); ++i) {
        const auto& g = cells_[i].ground;
        // Paint and crossing are road first: thin lines must not lose against what lies beside them.
        size_t best = 0;
        float weight = road_[i];
        for (size_t k = 3; k < g.size(); ++k) if (g[k] > weight) { best = k; weight = g[k]; }
        const float sure = weight / (seen_[i] + kDoubt);
        if (best == 0 && seen_[i] > kPainted) {
            const size_t paint = g[2] >= g[1] ? 2 : 1;
            if (g[paint] > kMarked * weight) best = paint;
        }
        const bool known = sure > kLeastSure;
        out.surface[i] = known ? static_cast<uint8_t>(best) : static_cast<uint8_t>(Surface::OTHER);
        out.sure[i] = known ? static_cast<uint8_t>(255 * std::min(1.0f, sure)) : 0;
    }
}

} // namespace world
} // namespace miles
