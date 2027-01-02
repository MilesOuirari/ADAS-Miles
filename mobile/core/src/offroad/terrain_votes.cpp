/// @file terrain_votes.cpp  One look at the ground, laid out on the map: heights, kinds and what cannot be seen.
#include "terrain_grid.hpp"
#include <algorithm>

namespace miles::offroad {
namespace {

constexpr float kNearestGround = 2;                ///< Closer than this may be the own bonnet; that ground was seen before from farther away [m]
constexpr float kFill = 0.2f;                      ///< Between two rows of the picture the ground is filled in steps of this size [m]
constexpr float kAbove = 0.15f;                    ///< A cell with something standing in it: its ground is at most this far above its lowest point [m]
constexpr float kGap = 0.5f;                       ///< Least length of hidden ground [m]
constexpr float kCoarsest = 1;                     ///< Where the next row of the picture should meet the ground farther away than this, no edge is looked for [m]
constexpr float kSteepest = 0.5f;                  ///< Slope with which the ground is carried on behind its last visible point

V3 turned(const Vec3& w, const V3& v) {            // Exp(w) * v
    const double x = static_cast<double>(w.x), y = static_cast<double>(w.y), z = static_cast<double>(w.z), a = std::sqrt(x * x + y * y + z * z);
    const V3 c{y * v.z - z * v.y, z * v.x - x * v.z, x * v.y - y * v.x};
    const V3 cc{y * c.z - z * c.y, z * c.x - x * c.z, x * c.y - y * c.x};
    const double s1 = a < 1e-6 ? 1 : std::sin(a) / a, s2 = a < 1e-6 ? 0.5 : (1 - std::cos(a)) / (a * a);
    return v + c * s1 + cc * s2;
}

} // namespace

Eye::Eye(const SlamView& view) {
    const auto axes = bodyAxes(view.pose);
    const Vec3 back{-view.turn.x, -view.turn.y, -view.turn.z};
    const auto level = [&](const V3& camera) {                                     // camera: right, down, ahead = body: y, z, x
        const V3 d = turned(back, camera);
        const auto part = [&](size_t i) { return d.z * axes[0][i] + d.x * axes[1][i] + d.y * axes[2][i]; };
        return V3{part(0), part(1), part(2)};
    };
    lens = {view.pose.place[0], view.pose.place[1], view.pose.place[2]};
    right = level({1, 0, 0});
    down = level({0, 1, 0});
    ahead = level({0, 0, 1});
}

void addKind(uint8_t kind, uint8_t sure, std::array<float, kKinds>& to) {
    if (kind >= kKinds) return;
    const float p = static_cast<float>(sure) / 255, rest = (1 - p) / (kKinds - 1);
    for (int k = 0; k < kKinds; ++k) to[static_cast<size_t>(k)] += k == kind ? p : rest;
}

void Votes::begin(int x0, int y0) {
    x0_ = x0;
    y0_ = y0;
    place_.assign(static_cast<size_t>(kSide * kSide), 0);
    votes_.clear();
    sums_.clear();
}

Vote* Votes::vote(double x, double y) {
    const int cx = static_cast<int>(std::floor(x / static_cast<double>(kCell))), cy = static_cast<int>(std::floor(y / static_cast<double>(kCell)));
    if (cx < x0_ || cy < y0_ || cx >= x0_ + kSide || cy >= y0_ + kSide) return nullptr;
    uint16_t& p = place_[static_cast<size_t>(cy - y0_) * kSide + static_cast<size_t>(cx - x0_)];
    if (p == 0) {
        Vote v;
        v.x = cx;
        v.y = cy;
        v.distance = static_cast<float>(std::hypot((cx + 0.5) * static_cast<double>(kCell) - lens_.x, (cy + 0.5) * static_cast<double>(kCell) - lens_.y));
        votes_.push_back(v);
        sums_.push_back({});
        p = static_cast<uint16_t>(votes_.size());
    }
    return &votes_[static_cast<size_t>(p - 1)];
}

void Votes::height(double x, double y, float up) {
    Vote* v = vote(x, y);
    if (!v) return;
    Sum& s = sums_[static_cast<size_t>(v - votes_.data())];
    s.up += up;
    s.count += 1;
    s.low = std::min(s.low, up);
}

void Votes::finish() {
    for (size_t i = 0; i < votes_.size(); ++i) {
        Vote& v = votes_[i];
        const Sum& s = sums_[i];
        if (s.count > 0) {
            v.up = std::min(s.up / s.count, s.low + kAbove);
            v.seen = true;
            v.hidden = false;
        }
        float all = 0;
        for (const float k : v.kind) all += k;
        if (all > 0) for (float& k : v.kind) k /= all;
    }
}

const std::vector<Vote>& Votes::read(const GroundLook& look, const FittedDepth& depth, const SlamView& view, int x0, int y0) {
    const Eye eye(view);
    lens_ = eye.lens;
    begin(x0, y0);
    const int columns = look.depth_columns, rows = look.depth_rows;
    const double wide = static_cast<double>(look.area.width()) / columns, high = static_cast<double>(look.area.height()) / rows;
    const bool kinds = !look.kind.empty();
    struct Spot { bool good = false, ground = false; double d = 0, x = 0, y = 0, up = 0, rise = 0; int row = 0; };       // rise: of the ray, per metre ahead
    const double lens_up = -eye.lens.z;
    for (int c = 0; c < columns; ++c) {
        const double x = (static_cast<double>(look.area.x0) + (c + 0.5) * wide - static_cast<double>(view.cam.cx)) / static_cast<double>(view.cam.fx);
        const V3 side = eye.ahead + eye.right * x;
        Spot last;                                 // the nearest usable one below this row
        double slope = 0;                          // of the ground up to there, along the ray
        for (int r = rows - 1; r >= 0; --r) {
            const double z = static_cast<double>(depth.ahead[static_cast<size_t>(r) * static_cast<size_t>(columns) + static_cast<size_t>(c)]);
            if (!(z > 0)) continue;
            const double y = (static_cast<double>(look.area.y0) + (r + 0.5) * high - static_cast<double>(view.cam.cy)) / static_cast<double>(view.cam.fy);
            const V3 ray = side + eye.down * y, p = eye.lens + ray * z;
            const double flat = std::hypot(ray.x, ray.y);
            Spot s{true, true, flat * z, p.x, p.y, -p.z, flat > 1e-6 ? -ray.z / flat : 1e6, r};
            uint8_t kind = static_cast<uint8_t>(GroundKind::UNKNOWN), sure = 0;
            if (kinds) {
                const size_t k = static_cast<size_t>((2 * r + 1) * look.kind_rows / (2 * rows)) * static_cast<size_t>(look.kind_columns) +
                                 static_cast<size_t>((2 * c + 1) * look.kind_columns / (2 * columns));
                kind = look.kind[k];
                sure = look.sure[k];
                s.ground = kind != static_cast<uint8_t>(GroundKind::HARD);         // a rock or a car is not the ground
            }
            const auto enter = [&](double px, double py, double up) {
                if (s.ground) height(px, py, static_cast<float>(up));
                if (kind < kKinds) if (Vote* v = vote(px, py)) addKind(kind, sure, v->kind);
            };
            if (s.d < static_cast<double>(kNearestGround)) continue;
            bool joined = false;
            if (last.good) {
                const double gap = s.d - last.d;
                // Where this ray would meet the ground if it went on as before.
                const double goes = last.up - slope * last.d - lens_up, falls = s.rise - slope;
                const double expected = falls < -1e-4 ? std::max(goes / falls, last.d) : 1e6;
                const double explained = std::max(static_cast<double>(kGap), 1.5 * (expected - last.d));
                joined = s.row == last.row - 1 && gap > 0 && gap <= explained;
                if (gap > explained && expected - last.d < static_cast<double>(kCoarsest)) {
                    const double end = std::min(s.d, static_cast<double>(kFarthestGround));
                    for (double d = last.d + 0.75 * static_cast<double>(kCell); d < end - 0.75 * static_cast<double>(kCell); d += static_cast<double>(kFill)) {
                        const double f = (d - last.d) / gap;
                        if (Vote* v = vote(last.x + f * (s.x - last.x), last.y + f * (s.y - last.y))) v->hidden = true;
                    }
                }
                if (joined && gap > 0.1) {
                    const double now = std::clamp((s.up - last.up) / gap, -static_cast<double>(kSteepest), static_cast<double>(kSteepest));
                    const double share = std::min(1.0, gap / 1.0);                 // over about the last metre
                    slope += share * (now - slope);
                }
            }
            if (s.d <= static_cast<double>(kFarthestGround)) {
                if (joined && last.ground && s.ground) {
                    const int steps = static_cast<int>((s.d - last.d) / static_cast<double>(kFill));
                    for (int k = 1; k <= steps; ++k) {
                        const double f = static_cast<double>(k) / (steps + 1);
                        enter(last.x + f * (s.x - last.x), last.y + f * (s.y - last.y), last.up + f * (s.up - last.up));
                    }
                }
                enter(s.x, s.y, s.up);
            }
            last = s;
        }
    }
    finish();
    return votes_;
}

} // namespace miles::offroad
