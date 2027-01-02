#include "offroad/way_points.hpp"
#include <unordered_map>

namespace miles::offroad {
namespace {

constexpr double kLeg = 3;                          ///< Longer legs get nodes in between [m]
constexpr double kCell = 8;                         ///< Of the grid that finds neighbours [m]
constexpr double kDetour = 25;                      ///< A detour shorter than this is not worth a thought [m]
/// Two passages run beside each other for this long: the same track [m]. 32 m missed half of the loops that share 14 m with the old track;
/// with 20 m nearly all are found, and serpentines 12 m apart are still never taken for one track (GPS alone: 2 of 40 at 10 m, 9 of 40 at 8 m).
constexpr double kTogether = 20;
constexpr double kLeastNear = 3, kMostNear = 6;     ///< [m]
constexpr double kSlack = 5, kPull = 0.25;          ///< Of the expected place [m]; what a metre away from it costs
constexpr double kAgainst = 8;                      ///< What a leg across or against the direction of the car costs, once or twice [m^2]
constexpr double kLook = 150, kBend = 30 * kDegree; ///< [m], [rad]

using Nodes = std::vector<Route::Node>;

size_t legOf(const Nodes& n, double along) {        // leg i runs from node i to node i + 1
    size_t a = 0, b = n.size() - 1;
    while (b - a > 1) { const size_t m = (a + b) / 2; (n[m].along <= along ? a : b) = m; }
    return a;
}
void placeAt(const Nodes& n, double along, double& x, double& y) {
    const size_t i = legOf(n, along);
    const double len = n[i + 1].along - n[i].along, part = len > 0 ? std::clamp((along - n[i].along) / len, 0.0, 1.0) : 0;
    x = n[i].x + part * (n[i + 1].x - n[i].x);
    y = n[i].y + part * (n[i + 1].y - n[i].y);
}
double toLeg(const Nodes& n, size_t i, double x, double y, double& part) {
    const double dx = n[i + 1].x - n[i].x, dy = n[i + 1].y - n[i].y, len = dx * dx + dy * dy;
    part = len > 0 ? std::clamp(((x - n[i].x) * dx + (y - n[i].y) * dy) / len, 0.0, 1.0) : 0;
    return std::hypot(x - n[i].x - part * dx, y - n[i].y - part * dy);
}
double toPiece(const Nodes& n, double x, double y, double from, double to) {
    double best = 1e18, part;
    for (size_t i = legOf(n, std::max(0.0, from)); i + 1 < n.size() && n[i].along <= to; ++i) if (!n[i + 1].gap) best = std::min(best, toLeg(n, i, x, y, part));
    return best;
}

/// Finds the places where the way comes back to itself.
class Detours {
public:
    explicit Detours(const Nodes& n) : n_(n), gaps_(n.size(), 0) {
        for (size_t i = 0; i < n.size(); ++i) {
            grid_[key(cell(n[i].x), cell(n[i].y))].push_back(static_cast<int>(i));
            gaps_[i] = (i ? gaps_[i - 1] : 0) + n[i].gap;
        }
    }
    /// The first passage of the place of node `i`, or -1.
    int first(size_t i) const {
        int best = -1;
        const int64_t cx = cell(n_[i].x), cy = cell(n_[i].y);
        for (int64_t a = -1; a <= 1; ++a) for (int64_t b = -1; b <= 1; ++b) {
            const auto c = grid_.find(key(cx + a, cy + b));
            if (c == grid_.end()) continue;
            for (const int j : c->second) {             // in rising order
                if (best >= 0 && j >= best) break;
                if (n_[static_cast<size_t>(j)].along > n_[i].along - kDetour) break;
                if (same(i, static_cast<size_t>(j))) { best = j; break; }
            }
        }
        return best;
    }

private:
    static int64_t cell(double v) { return static_cast<int64_t>(std::floor(v / kCell)); }
    static int64_t key(int64_t x, int64_t y) { return x * 1000003 + y; }
    double sigma(size_t i, size_t j) const {
        const bool broken = gaps_[i] != gaps_[j];
        return apart(n_[i].driven, n_[i].fix, n_[i].alone || broken, n_[j].driven, n_[j].fix, n_[j].alone);
    }
    bool same(size_t i, size_t j) const {
        const double off = std::hypot(n_[i].x - n_[j].x, n_[i].y - n_[j].y), sure = sigma(i, j), near = std::clamp(1.5 * sure, kLeastNear, kMostNear);
        if (sure > 12) return false;                    // the picture of the way is not good enough for that
        return (off < near && (together(i, j, near, sure, 1) || together(i, j, near, sure, -1))) || (off < 2 * kLeg && crosses(i, j, sure));
    }
    /// Both passages of the same track, once there and back (+1) or twice in the same direction (-1).
    bool together(size_t i, size_t j, double near, double sure, int direction) const {
        const double a = n_[i].along, b = n_[j].along;
        for (double d = 4; d <= kTogether; d += 4) {
            if (direction > 0 && a - d <= b + d) return true;       // they met where the car turned round
            if (a - d < 0 || b + direction * d < 0) return false;
            double x, y;
            placeAt(n_, a - d, x, y);
            if (toPiece(n_, x, y, b + direction * d - 6 - sure, b + direction * d + 6 + sure) > near) return false;
        }
        return true;
    }
    /// Two tracks that cross so clearly that no error can have made it up.
    bool crosses(size_t i, size_t j, double sure) const {
        const double d = std::max(10.0, 3 * sure), a = n_[i].along, b = n_[j].along;
        if (a + d > n_.back().along || b - d < 0 || a - d < b + d) return false;
        double p[4][2];
        placeAt(n_, a - d, p[0][0], p[0][1]);
        placeAt(n_, a + d, p[1][0], p[1][1]);
        placeAt(n_, b - d, p[2][0], p[2][1]);
        placeAt(n_, b + d, p[3][0], p[3][1]);
        const auto side = [](const double* from, const double* to, const double* q) {
            const double x = to[0] - from[0], y = to[1] - from[1], len = std::hypot(x, y);
            return len > 1 ? (x * (q[1] - from[1]) - y * (q[0] - from[0])) / len : 0;
        };
        const double s0 = side(p[2], p[3], p[0]), s1 = side(p[2], p[3], p[1]), s2 = side(p[0], p[1], p[2]), s3 = side(p[0], p[1], p[3]), least = std::max(4.0, 1.5 * sure);
        return s0 * s1 < 0 && s2 * s3 < 0 && std::min({std::fabs(s0), std::fabs(s1), std::fabs(s2), std::fabs(s3)}) > least;
    }

    const Nodes& n_;
    std::vector<int> gaps_;
    std::unordered_map<int64_t, std::vector<int>> grid_;
};

/// Nodes first ... last were recorded without GPS, node first - 1 with it, and at node `at` the car was (x, y) away from where it was believed.
void layBetween(Nodes& n, size_t first, size_t last, size_t at, double x, double y, double gps) {
    const double v0 = sq(n[first - 1].fix), v1 = sq(n[at].fix), d0 = n[first - 1].driven, d1 = n[at].driven, off = std::hypot(x, y);
    if (!std::isfinite(v1) || !std::isfinite(v0) || std::sqrt(v1) < 1.5 * std::hypot(gps, 1.0)) return;     // as good as GPS anyway
    for (size_t i = first; i <= last; ++i) {
        const double part = i >= at ? 1 : v1 > 2 * v0 ? std::clamp((sq(n[i].fix) - v0) / (v1 - v0), 0.0, 1.0) : std::clamp((n[i].driven - d0) / std::max(d1 - d0, 1.0), 0.0, 1.0);
        const double nearer = std::min(std::fabs(n[i].driven - d0), std::fabs(d1 - n[i].driven));
        n[i].x += part * x;
        n[i].y += part * y;
        n[i].bent_x = static_cast<float>(part * x);
        n[i].bent_y = static_cast<float>(part * y);
        n[i].fix = static_cast<float>(std::min<double>(n[i].fix, std::hypot(std::max(gps, std::sqrt(v0)), 0.3 + 0.01 * nearer, off * std::sqrt(part * (1 - part)))));
        n[i].estimated = false;
    }
}
/// First node of the part without GPS that node `i` belongs to; 0 = there is none, or no place before it that GPS knew.
size_t withoutGps(const Nodes& n, size_t i) {
    while (i > 0 && n[i].estimated && !n[i].alone) --i;
    return n[i].estimated ? 0 : i + 1;
}

void measure(Nodes& n) {
    for (size_t i = 0; i < n.size(); ++i) n[i].along = i ? n[i - 1].along + std::hypot(n[i].x - n[i - 1].x, n[i].y - n[i - 1].y) : 0;
}

} // namespace

double apart(float driven_a, float fix_a, bool alone_a, float driven_b, float fix_b, bool alone_b) {
    const double gps = std::hypot(static_cast<double>(fix_a), static_cast<double>(fix_b));
    if (alone_a || alone_b) return gps;
    return std::min(gps, 0.3 + 0.01 * std::fabs(static_cast<double>(driven_a) - static_cast<double>(driven_b)));
}

void Route::build(const std::vector<Mark>& marks, int32_t end, const Return& back) {
    nodes_.clear();
    mark_.clear();
    std::vector<int32_t> chain;
    for (int32_t i = end; i >= 0 && static_cast<size_t>(i) < marks.size(); i = marks[static_cast<size_t>(i)].before) {
        chain.push_back(i);
        if (marks[static_cast<size_t>(i)].before >= i) break;           // cannot be: a file made by somebody else
    }
    if (chain.empty()) return;
    Nodes all;
    std::vector<int32_t> mark;
    std::vector<size_t> ends;                       // nodes with which GPS was there again
    for (size_t k = chain.size(); k-- > 0;) {
        const Mark& m = marks[static_cast<size_t>(chain[k])];
        Node b;
        b.x = m.p.x; b.y = m.p.y; b.driven = m.driven; b.fix = m.fix; b.alone = m.alone; b.gap = m.p.gap && !all.empty(); b.estimated = m.p.estimated;
        if (!all.empty()) {
            const Node a = all.back();
            if (a.estimated && !a.alone && !b.estimated && !m.torn) ends.push_back(all.size());
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            const int pieces = b.gap ? 1 : std::clamp(static_cast<int>(std::ceil(len / kLeg)), 1, 100);
            for (int i = 1; i < pieces; ++i) {
                Node c = b;
                const double part = static_cast<double>(i) / pieces;
                c.x = a.x + part * (b.x - a.x); c.y = a.y + part * (b.y - a.y);
                c.along = a.along + part * len;
                c.driven = a.driven + static_cast<float>(part) * (b.driven - a.driven);
                all.push_back(c);
                mark.push_back(chain[k]);
            }
            b.along = a.along + len;
        }
        all.push_back(b);
        mark.push_back(chain[k]);
    }
    if (all.size() < 2) { nodes_ = all; mark_ = mark; return; }
    // The first metres are driven before SLAM knows its place on the map. As soon as it does, they hang on that place.
    size_t k = 0;
    while (k < all.size() && !std::isfinite(all[k].fix) && !all[k].alone && (k == 0 || !all[k].gap)) ++k;
    if (k < all.size() && !all[k].gap && std::isfinite(all[k].fix))
        for (size_t i = 0; i < k; ++i) all[i].fix = static_cast<float>(std::hypot(static_cast<double>(all[k].fix), 0.3 + 0.01 * (static_cast<double>(all[k].driven) - static_cast<double>(all[i].driven))));
    for (const size_t i : ends) {
        const size_t first = withoutGps(all, i - 1);
        if (first == 0) continue;
        // Where the next point would be without the offset: straight on, as far as the car drove. After a turn on the way back it is right here.
        const Node &a = all[i - 1], &b = all[first < i - 1 ? i - 2 : i - 1];
        const double step = mark[i] == mark[i - 1] + 1 ? std::min(static_cast<double>(all[i].driven) - a.driven, 20.0) : 0, len = std::hypot(a.x - b.x, a.y - b.y), s = len > 0 ? step / len : 0;
        layBetween(all, first, i - 1, i - 1, all[i].x - a.x - s * (a.x - b.x), all[i].y - a.y - s * (a.y - b.y), all[i].fix);
        if (!all[i - 1].estimated && std::hypot(all[i].x - all[i - 1].x, all[i].y - all[i - 1].y) < 8) all[i].gap = false;
    }
    if (back.known && all.back().estimated) {
        size_t at = all.size() - 1;
        while (at > 0 && mark[at] > back.mark) --at;
        const size_t first = withoutGps(all, all.size() - 1);
        if (first > 0 && at >= first) layBetween(all, first, all.size() - 1, at, back.x, back.y, back.gps);
    }
    measure(all);
    const Detours detours(all);
    for (size_t i = all.size() - 1;;) {
        nodes_.push_back(all[i]);
        mark_.push_back(mark[i]);
        if (i == 0) break;
        const int j = detours.first(i);
        if (j >= 0) { nodes_.back().gap = false; i = static_cast<size_t>(j); } else --i;
    }
    std::reverse(nodes_.begin(), nodes_.end());
    std::reverse(mark_.begin(), mark_.end());
    measure(nodes_);
}

void Route::bend(const Return& back, double& along) {
    if (empty()) return;
    const size_t leg = legAt(along);
    const double len = nodes_[leg + 1].along - nodes_[leg].along, part = len > 0 ? (along - nodes_[leg].along) / len : 0;
    const size_t at = part > 0.5 ? leg + 1 : leg, first = nodes_[at].estimated ? withoutGps(nodes_, at) : 0;
    if (!back.known || first == 0) return;
    size_t last = at;
    while (last + 1 < nodes_.size() && nodes_[last + 1].estimated) ++last;
    layBetween(nodes_, first, last, at, back.x, back.y, back.gps);
    measure(nodes_);
    along = nodes_[leg].along + part * (nodes_[leg + 1].along - nodes_[leg].along);
}

size_t Route::legAt(double along) const { return legOf(nodes_, along); }

Route::Spot Route::onLeg(size_t i, double x, double y) const {
    const Node &a = nodes_[i], &b = nodes_[i + 1];
    Spot s;
    double part;
    s.away = toLeg(nodes_, i, x, y, part);
    s.leg = i;
    s.x = a.x + part * (b.x - a.x);
    s.y = a.y + part * (b.y - a.y);
    s.along = a.along + part * (b.along - a.along);
    s.in_gap = b.gap;
    s.back = std::atan2(a.y - b.y, a.x - b.x);
    return s;
}

Route::Spot Route::nearest(double x, double y, double from, double to, double expected, double heading) const {
    Spot best;
    if (empty()) return best;
    double least = 1e300;
    for (size_t i = legAt(std::max(0.0, from)); i + 1 < nodes_.size() && nodes_[i].along <= to; ++i) {
        double part;
        const double away = toLeg(nodes_, i, x, y, part), along = nodes_[i].along + part * (nodes_[i + 1].along - nodes_[i].along);
        double cost = sq(away) + kPull * sq(std::max(0.0, std::fabs(along - expected) - kSlack));
        if (std::isfinite(heading)) cost += kAgainst * (1 - std::cos(std::atan2(nodes_[i].y - nodes_[i + 1].y, nodes_[i].x - nodes_[i + 1].x) - heading));
        if (cost < least) { least = cost; best = onLeg(i, x, y); }
    }
    // The direction of a single leg is noise: take that of some metres around.
    const Spot a = at(std::min(length(), best.along + 4)), b = at(std::max(0.0, best.along - 4));
    if (!best.in_gap && std::hypot(b.x - a.x, b.y - a.y) > 1) best.back = std::atan2(b.y - a.y, b.x - a.x);
    best.aside = -std::sin(best.back) * (best.x - x) + std::cos(best.back) * (best.y - y);
    return best;
}

Route::Spot Route::nearest(double x, double y) const {
    if (empty()) return {};
    double part, least = 1e18;
    for (size_t i = 0; i + 1 < nodes_.size(); ++i) least = std::min(least, toLeg(nodes_, i, x, y, part));
    // Of two that are about equally near, the one nearer to the start.
    size_t i = 0;
    while (toLeg(nodes_, i, x, y, part) > least + 1) ++i;
    while (i + 2 < nodes_.size() && toLeg(nodes_, i + 1, x, y, part) < toLeg(nodes_, i, x, y, part)) ++i;
    const double along = onLeg(i, x, y).along;
    return nearest(x, y, along - 3, along + 3, along);
}

double Route::overGap(double from, double to) const {
    if (empty()) return to;
    for (size_t i = legAt(std::clamp(from, 0.0, length())) + 1; i-- > 0 && nodes_[i + 1].along > to;)
        if (nodes_[i + 1].gap && nodes_[i + 1].along - nodes_[i].along > 5) return std::min(to, nodes_[i].along);
    return to;
}

Route::Spot Route::at(double along) const {
    Spot s;
    if (empty()) return s;
    along = std::clamp(along, 0.0, length());
    const size_t i = legAt(along);
    placeAt(nodes_, along, s.x, s.y);
    s.along = along;
    s.away = 0;
    s.leg = i;
    s.in_gap = nodes_[i + 1].gap;
    s.back = std::atan2(nodes_[i].y - nodes_[i + 1].y, nodes_[i].x - nodes_[i + 1].x);
    return s;
}

bool Route::bend(double along, double& turn, double& in) const {
    if (empty()) return false;
    constexpr double kStep = 2, kChord = 5, kWindow = 20;
    std::vector<double> way;                        // directions, unwrapped, every 2 m on the way back
    for (double u = 0; u <= kLook + 60 && along - u - kChord >= 0; u += kStep) {
        const Spot a = at(along - u + kChord), b = at(along - u - kChord);
        if (a.in_gap || b.in_gap) break;
        const double d = std::atan2(b.y - a.y, b.x - a.x);
        way.push_back(way.empty() ? d : way.back() + wrap(d - way.back()));
    }
    const size_t window = static_cast<size_t>(kWindow / kStep), few = 4;
    for (size_t i = 0; i + window < way.size() && static_cast<double>(i) * kStep < kLook; ++i) {
        const double over = way[i + window] - way[i];
        if (std::fabs(over) < kBend) continue;
        const double sign = over > 0 ? 1 : -1;
        size_t from = i, to = i + window;
        while (from < to && sign * (way[from + 1] - way[i]) < 5 * kDegree) ++from;
        while (to + few < way.size() && sign * (way[to + few] - way[to]) > 6 * kDegree) ++to;
        turn = way[to] - way[i];
        in = static_cast<double>(from) * kStep;
        return true;
    }
    return false;
}

int32_t Route::markAt(double along) const {
    if (nodes_.empty()) return -1;
    if (nodes_.size() < 2) return mark_[0];
    const size_t i = legAt(along);
    return mark_[along - nodes_[i].along > nodes_[i + 1].along - along ? i + 1 : i];
}

std::vector<uint32_t> Route::points() const {
    std::vector<uint32_t> p;
    for (const int32_t m : mark_) if (p.empty() || p.back() != static_cast<uint32_t>(m)) p.push_back(static_cast<uint32_t>(m));
    return p;
}

} // namespace miles::offroad
