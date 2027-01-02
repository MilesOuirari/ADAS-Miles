/// @file terrain_map.cpp  Collects looks from many places and what the wheels felt in one rolling map.
#include "terrain_grid.hpp"
#include <algorithm>
#include <mutex>

namespace miles {
namespace offroad {
namespace {

constexpr float kLeaning = 0.03f;                  ///< The whole look stands on edge by this much: scale, pose and lens together [m/m]
constexpr float kDrift = 0.01f;                    ///< An old height grows worse with the way driven since [m/m]
constexpr float kDrivenSigma = 0.05f;              ///< [m]
constexpr float kAlike = 0.8f;                     ///< Looks are wrong together: correlation of their errors
constexpr float kContradicts = 3;                  ///< In sigmas
constexpr float kLook = 40, kMostLooks = 240;      ///< Units of the evidence for a kind: one near look, and the most that is kept
constexpr float kKindDoubt = 20;
constexpr float kHalfWidth = 0.9f;                 ///< Of the strip that counts as driven over [m]
constexpr double kStrip = 0.2;                     ///< Step in which the strip is entered [m]
constexpr double kLongestJump = 3, kLongestPause = 1;              ///< Between two places of the car that are joined [m], [s]
constexpr double kMountWay = 20, kMountLeast = 2;  ///< Driven way over which the direction of the car in the holder is averaged [m]
constexpr size_t kTests = 200, kLeastTests = 40;   ///< One per 0.25 m: the last 50 m, and at least 10 m
constexpr double kPublishGap = 0.5;                ///< [s]

/// Relative error of a distance after bending. Together with kLeaning this is what was measured on the drives it was tried on. On a part
/// of a drive that nothing was tried on the heights were 2.3 times as wrong as that: TerrainSheet::off, which the map measures itself
/// while driving, is the number to trust.
float depthError(float z) {
    constexpr float at[] = {6, 12, 20}, error[] = {0.10f, 0.15f, 0.25f};
    if (z <= at[0]) return error[0];
    const int k = z < at[1] ? 0 : 1;
    return error[k] + (error[k + 1] - error[k]) * (z - at[k]) / (at[k + 1] - at[k]);
}

} // namespace

void Grid::follow(double x, double y) {
    const int nx = whole(x) - kSide / 2, ny = whole(y) - kSide / 2;
    if (!laid_ || std::abs(nx - x0_) >= kSide || std::abs(ny - y0_) >= kSide) {
        clear();
    } else {
        for (int cx = nx > x0_ ? x0_ + kSide : nx; cx < (nx > x0_ ? nx + kSide : x0_); ++cx) for (int r = 0; r < kSide; ++r) at(cx, r) = {};
        for (int cy = ny > y0_ ? y0_ + kSide : ny; cy < (ny > y0_ ? ny + kSide : y0_); ++cy) for (int c = 0; c < kSide; ++c) at(c, cy) = {};
    }
    x0_ = nx;
    y0_ = ny;
    laid_ = true;
}

} // namespace offroad

using namespace offroad;

struct TerrainMap::Impl {
    Grid  grid;
    Votes votes;
    bool  begun = false;
    uint32_t piece = 0, resized = 0;
    V3    along;                                   ///< Direction in which the car drives, body axes: how the phone sits in the car
    double along_way = 0;
    struct Wheel { bool known = false; Time t = 0; V3 foot, right; } last;
    std::array<std::vector<float>, kBands> wrong;  ///< Newest |errors| of each band [m]
    std::array<size_t, kBands> next{};
    int   x0 = kSide, x1 = 0, y0 = kSide, y1 = 0;  ///< Cells that changed since the last sheet, counted from the corner of the grid
    Time  published = -1e18;
    uint32_t version = 0;
    mutable std::mutex lock;                       ///< Only for `sheet`
    std::shared_ptr<const TerrainSheet> sheet;

    void clear() {
        grid.clear();
        begun = false;
        last.known = false;
        for (auto& w : wrong) w.clear();
        next = {};
        const std::lock_guard<std::mutex> hold(lock);
        sheet = nullptr;
    }

    static bool usable(const SlamPose& p) {
        return (p.state == SlamState::TRACKING || p.state == SlamState::COASTING) &&
               std::isfinite(p.place[0]) && std::isfinite(p.place[1]) && std::isfinite(p.place[2]) &&
               std::fabs(p.place[0]) < 1e6 && std::fabs(p.place[1]) < 1e6;
    }

    void follow(const SlamPose& p) {
        if (begun && (p.piece != piece || p.resized != resized)) clear();
        begun = true;
        piece = p.piece;
        resized = p.resized;
        const int was_x = grid.x0(), was_y = grid.y0();
        grid.follow(p.place[0], p.place[1]);
        x0 -= grid.x0() - was_x; x1 -= grid.x0() - was_x;
        y0 -= grid.y0() - was_y; y1 -= grid.y0() - was_y;
        if (x0 < 0 || y0 < 0) { x0 = std::max(x0, 0); y0 = std::max(y0, 0); }
    }

    void changed(int x, int y) {
        x0 = std::min(x0, x - grid.x0()); x1 = std::max(x1, x - grid.x0() + 1);
        y0 = std::min(y0, y - grid.y0()); y1 = std::max(y1, y - grid.y0() + 1);
    }

    void addKinds(Cell& cell, const std::array<float, kKinds>& p, float distance) {
        const float weight = kLook / (1 + (distance / 10) * (distance / 10));
        std::array<float, kKinds> sum{};
        float all = 0;
        for (size_t k = 0; k < sum.size(); ++k) all += sum[k] = static_cast<float>(cell.kind[k]) + weight * p[k];
        const float keep = all > kMostLooks ? kMostLooks / all : 1;
        for (size_t k = 0; k < sum.size(); ++k) cell.kind[k] = static_cast<uint8_t>(std::lround(keep * sum[k]));
    }

    void enter(const std::vector<Vote>& all, const SlamPose& pose) {
        const float lens = static_cast<float>(-pose.place[2]), way = static_cast<float>(pose.way);
        for (const Vote& v : all) {
            if (!grid.inside(v.x, v.y)) continue;
            Cell& cell = grid.at(v.x, v.y);
            bool touched = false;
            for (const float k : v.kind) if (k > 0) { addKinds(cell, v.kind, v.distance); touched = true; break; }
            if (v.seen) { height(cell, v, lens, way); touched = true; }
            else if (v.hidden && !(cell.flags & (TerrainCell::SEEN | TerrainCell::HIDDEN))) { cell.flags |= TerrainCell::HIDDEN; touched = true; }
            if (touched) changed(v.x, v.y);
        }
    }

    static void height(Cell& cell, const Vote& v, float lens, float way) {
        const float sigma = std::hypot(depthError(v.distance) * std::max(0.5f, std::fabs(lens - v.up)), kLeaning * v.distance);
        const float var = sigma * sigma, old = (way - cell.way) * kDrift;
        float before = cell.var + old * old;
        if ((cell.flags & TerrainCell::DRIVEN) && before < var) return;            // the wheels know it better
        if (cell.looks < 255) ++cell.looks;
        const float e = v.up - cell.up;
        if (!(cell.flags & TerrainCell::SEEN) || (cell.flags & TerrainCell::DRIVEN) ||
            (e * e > kContradicts * kContradicts * (before + var) && var <= before)) {
            cell.up = v.up;
            cell.var = var;
        } else if (e * e <= kContradicts * kContradicts * (before + var)) {
            // The best mean of two numbers that are wrong together: a near look is hardly spoilt by many far ones.
            const float both = kAlike * std::sqrt(before * var), share = std::clamp((before - both) / (before + var - 2 * both), 0.0f, 1.0f);
            cell.up += share * e;
            cell.var = (1 - share) * (1 - share) * before + share * share * var + 2 * share * (1 - share) * both;
        } else {
            return;                                // a far look against a near one
        }
        cell.way = way;
        cell.flags = TerrainCell::SEEN;
        const int band = bandOf(v.distance);
        if (band >= 0 && std::isnan(cell.first[static_cast<size_t>(band)])) cell.first[static_cast<size_t>(band)] = cell.up;
    }

    /// The network has no size for its depth: the kinds still belong to cells whose height is known.
    bool kindsOnly(const GroundLook& look, const SlamView& view) {
        if (look.kind.empty() || look.kind_columns < 1 || look.kind_rows < 1 || !(look.area.width() > 0 && look.area.height() > 0)) return false;
        const Eye eye(view);
        struct Seen { int x, y; size_t pixel; float z; };
        std::vector<Seen> seen;
        std::vector<float> nearest(look.kind.size(), kInf);
        const double across = look.kind_columns / static_cast<double>(look.area.width()), down = look.kind_rows / static_cast<double>(look.area.height());
        for (int y = grid.y0(); y < grid.y0() + kSide; ++y) for (int x = grid.x0(); x < grid.x0() + kSide; ++x) {
            const Cell& cell = grid.at(x, y);
            if (!(cell.flags & TerrainCell::SEEN)) continue;
            const V3 d = V3{(x + 0.5) * static_cast<double>(kCell), (y + 0.5) * static_cast<double>(kCell), -static_cast<double>(cell.up)} - eye.lens;
            const auto dot = [&](const V3& a) { return a.x * d.x + a.y * d.y + a.z * d.z; };
            const double z = dot(eye.ahead);
            if (z < 1 || z > static_cast<double>(kFarthestGround)) continue;
            const double c = (dot(eye.right) / z * static_cast<double>(view.cam.fx) + static_cast<double>(view.cam.cx - look.area.x0)) * across;
            const double r = (dot(eye.down) / z * static_cast<double>(view.cam.fy) + static_cast<double>(view.cam.cy - look.area.y0)) * down;
            if (!(c >= 0 && r >= 0 && c < look.kind_columns && r < look.kind_rows)) continue;
            const size_t pixel = static_cast<size_t>(r) * static_cast<size_t>(look.kind_columns) + static_cast<size_t>(c);
            seen.push_back({x, y, pixel, static_cast<float>(z)});
            nearest[pixel] = std::min(nearest[pixel], static_cast<float>(z));
        }
        bool any = false;
        for (const Seen& s : seen) {
            if (s.z > 1.3f * nearest[s.pixel] + 0.5f || look.kind[s.pixel] >= kKinds) continue;          // behind something nearer
            std::array<float, kKinds> p{};
            offroad::addKind(look.kind[s.pixel], look.sure[s.pixel], p);
            addKinds(grid.at(s.x, s.y), p, s.z);
            changed(s.x, s.y);
            any = true;
        }
        return any;
    }

    /// Compares what the map said about a place from afar with where the wheels are now.
    void test(Cell& cell, float up) {
        for (size_t b = 0; b < wrong.size(); ++b) {
            if (std::isnan(cell.first[b])) continue;
            const float e = std::fabs(cell.first[b] - up);
            if (wrong[b].size() < kTests) wrong[b].push_back(e);
            else wrong[b][next[b]++ % kTests] = e;
        }
    }

    struct Stand { V3 down, right; };
    /// The phone leans in its holder; the car stands square to the direction in which it drives.
    Stand stand(const SlamPose& pose) const {
        V3 f = along_way >= kMountLeast ? along : V3{1, 0, 0};
        f = f * (1 / std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z));
        const double side = 1 / std::sqrt(std::max(1e-6, 1 - f.y * f.y));
        const V3 r{-f.y * f.x * side, (1 - f.y * f.y) * side, -f.y * f.z * side}, d{f.y * r.z - f.z * r.y, f.z * r.x - f.x * r.z, f.x * r.y - f.y * r.x};
        const auto axes = bodyAxes(pose);
        const auto level = [&](const V3& b) {
            return V3{b.x * axes[0][0] + b.y * axes[1][0] + b.z * axes[2][0], b.x * axes[0][1] + b.y * axes[1][1] + b.z * axes[2][1],
                      b.x * axes[0][2] + b.y * axes[1][2] + b.z * axes[2][2]};
        };
        return {level(d), level(r)};
    }

    void drove(const SlamPose& pose, float lens_height, float shaking) {
        const double v = std::hypot(static_cast<double>(pose.speed[0]), static_cast<double>(pose.speed[1]), static_cast<double>(pose.speed[2]));
        const V3 lens{pose.place[0], pose.place[1], pose.place[2]};
        const double since = last.known ? std::min(1.0, std::max(0.0, pose.t - last.t)) : 0;
        if (v > 1 && static_cast<double>(pose.speed[0]) > 0.5 * v) {               // not backwards and not sliding
            const double way = std::max(v * since, 1e-3);
            along_way = std::min(along_way + way, kMountWay);
            const V3 d = V3{static_cast<double>(pose.speed[0]), static_cast<double>(pose.speed[1]), static_cast<double>(pose.speed[2])} * (1 / v);
            along = along + (d - along) * std::min(1.0, way / along_way);
        }
        const Stand car = stand(pose);
        const Wheel now{true, pose.t, lens + car.down * static_cast<double>(lens_height), car.right};
        const double jump = last.known ? std::hypot(now.foot.x - last.foot.x, now.foot.y - last.foot.y) : 1e9;
        if (jump < 0.1) { last.t = now.t; return; }
        const bool joined = jump < kLongestJump && now.t - last.t < kLongestPause && now.t >= last.t;
        const int steps = joined ? static_cast<int>(std::ceil(jump / kStrip)) : 1;
        // A body that shakes with this acceleration on waves of 2 m length moves so far. A scale, not a measurement.
        const double beat = 3.14159 * std::clamp(v, 1.5, 4.0);
        const float rough = shaking > 0 && std::isfinite(shaking) ? shaking / static_cast<float>(beat * beat) : 0;
        for (int k = 1; k <= steps; ++k) {
            const double s = static_cast<double>(k) / steps;
            const V3 foot = joined ? last.foot + (now.foot - last.foot) * s : now.foot, right = joined ? last.right + (now.right - last.right) * s : now.right;
            const int across = static_cast<int>(static_cast<double>(kHalfWidth) / kStrip);
            for (int q = -across; q <= across; ++q) {
                const V3 p = foot + right * (q * kStrip);
                const int x = Grid::whole(p.x), y = Grid::whole(p.y);
                if (!grid.inside(x, y)) continue;
                Cell& cell = grid.at(x, y);
                const float up = static_cast<float>(-p.z);
                if (q == 0 && !(cell.flags & TerrainCell::DRIVEN)) test(cell, up);
                cell.up = up;
                cell.var = kDrivenSigma * kDrivenSigma;
                cell.way = static_cast<float>(pose.way);
                cell.rough = rough;
                cell.first = {{NAN, NAN, NAN}};
                cell.flags = TerrainCell::SEEN | TerrainCell::DRIVEN;
                changed(x, y);
            }
        }
        last = now;
    }

    void publish(const SlamPose& pose) {
        std::shared_ptr<const TerrainSheet> old;
        { const std::lock_guard<std::mutex> hold(lock); old = sheet; }
        auto s = std::make_shared<TerrainSheet>();
        s->t = pose.t;
        s->piece = piece;
        s->resized = resized;
        s->cell = kCell;
        s->columns = s->rows = kSide;
        s->x = grid.x0() * static_cast<double>(kCell);
        s->y = grid.y0() * static_cast<double>(kCell);
        s->version = ++version;
        s->cells.resize(static_cast<size_t>(kSide * kSide));
        const int shift_x = old ? grid.x0() - Grid::whole(old->x + 0.5 * static_cast<double>(kCell)) : 0;
        const int shift_y = old ? grid.y0() - Grid::whole(old->y + 0.5 * static_cast<double>(kCell)) : 0;
        for (int r = 0; r < kSide; ++r) for (int c = 0; c < kSide; ++c) {
            const Cell& from = grid.at(grid.x0() + c, grid.y0() + r);
            TerrainCell& to = s->cells[static_cast<size_t>(r) * kSide + static_cast<size_t>(c)];
            to.slope = to.step = to.rough = NAN;
            to.flags = from.flags;
            to.looks = from.looks;
            float all = 0;
            size_t best = 0;
            for (size_t k = 0; k < from.kind.size(); ++k) { all += from.kind[k]; if (from.kind[k] > from.kind[best]) best = k; }
            if (all > 0) {
                to.kind = static_cast<uint8_t>(best);
                to.sure = static_cast<uint8_t>(std::lround(255 * static_cast<float>(from.kind[best]) / (all + kKindDoubt)));
            }
            if (!(from.flags & TerrainCell::SEEN)) continue;
            const float age = (static_cast<float>(pose.way) - from.way) * kDrift;
            to.up = from.up;
            to.sigma = std::sqrt(from.var + age * age);
            if (old && c + shift_x >= 0 && c + shift_x < kSide && r + shift_y >= 0 && r + shift_y < kSide) {
                const TerrainCell& was = old->cells[static_cast<size_t>(r + shift_y) * kSide + static_cast<size_t>(c + shift_x)];
                to.slope = was.slope;
                to.step = was.step;
                to.rough = was.rough;
            }
            if (from.flags & TerrainCell::DRIVEN) to.rough = from.rough;
        }
        shapeCells(*s, x0 - 2, x1 + 2, y0 - 2, y1 + 2);
        x0 = y0 = kSide;
        x1 = y1 = 0;
        for (size_t b = 0; b < wrong.size(); ++b) {
            if (wrong[b].size() < kLeastTests) continue;
            std::vector<float> e = wrong[b];
            const auto most = e.begin() + static_cast<long>(0.68 * static_cast<double>(e.size()));
            std::nth_element(e.begin(), most, e.end());
            s->off[b] = *most;
        }
        published = pose.t;
        const std::lock_guard<std::mutex> hold(lock);
        sheet = std::move(s);
    }
};

TerrainMap::TerrainMap() : impl_(std::make_unique<Impl>()) {}
TerrainMap::~TerrainMap() = default;

bool TerrainMap::add(const GroundLook& look, const SlamView& view) {
    Impl& m = *impl_;
    if (!Impl::usable(view.pose) || !(view.cam.fx > 0 && view.cam.fy > 0)) return false;
    m.follow(view.pose);
    FittedDepth depth;
    const V3 down = m.stand(view.pose).down;
    const bool sized = fitDepth(look, view, depth, &down);
    if (sized) m.enter(m.votes.read(look, depth, view, m.grid.x0(), m.grid.y0()), view.pose);
    if (sized || m.kindsOnly(look, view)) m.publish(view.pose);
    return sized;
}

void TerrainMap::add(const SlamView& view) {
    Impl& m = *impl_;
    if (!Impl::usable(view.pose) || !(view.cam.fx > 0 && view.cam.fy > 0)) return;
    m.follow(view.pose);
    m.enter(m.votes.read(view, m.grid.x0(), m.grid.y0()), view.pose);
    m.publish(view.pose);
}

void TerrainMap::drove(const SlamPose& pose, float lens_height, float shaking) {
    Impl& m = *impl_;
    if (!Impl::usable(pose) || !(lens_height > 0.2f && lens_height < 5)) return;
    m.follow(pose);
    m.drove(pose, lens_height, shaking);
    if (pose.t - m.published >= kPublishGap || pose.t < m.published) m.publish(pose);
}

void TerrainMap::clear() {
    impl_->clear();
    impl_->along = {};
    impl_->along_way = 0;
}

std::shared_ptr<const TerrainSheet> TerrainMap::sheet() const {
    const std::lock_guard<std::mutex> hold(impl_->lock);
    return impl_->sheet;
}

} // namespace miles
