#include "miles/surroundings.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float kNetScale  = 1.4f;         ///< The road network is this much worse than it says
constexpr float kSame      = 2.0f;         ///< Standard deviations within which both mean the same edge
constexpr float kSureAlone = 0.8f;         ///< Without the map only points of the network better than this count [m]
constexpr float kLongest   = 6.0f;         ///< Between two points of the network; more is a gap [m]
constexpr float kApart     = 1.0f;         ///< Points of the network closer to the end of the map's edge are left out [m]
constexpr float kJump      = 0.6f;         ///< Sideways per metre; more is another edge
constexpr float kBeyond    = 1.2f;         ///< Behind an edge there is no road at this distance [m]
constexpr float kMouth     = 2.0f;         ///< Room beside the mouth of a side road [m]

bool at(const RoadEdge& e, float x, float& y, float& sigma) {
    for (size_t i = 0; i + 1 < e.points.size(); ++i) {
        const RoadEdge::Point &a = e.points[i], &b = e.points[i + 1];
        if (x < a.x || x > b.x || b.x - a.x > kLongest || b.x <= a.x || (i < e.open.size() && e.open[i])) continue;
        const float k = (x - a.x) / (b.x - a.x);
        y = a.y + k * (b.y - a.y);
        sigma = a.sigma + k * (b.sigma - a.sigma);
        return true;
    }
    return false;
}

bool isRoad(const GroundMap& g, float x, float y) {
    const float c = std::cos(g.heading), s = std::sin(g.heading), dx = x - g.x, dy = y - g.y;
    const float row = (dx * c + dy * s) / g.cell, column = (dy * c - dx * s) / g.cell;
    if (!(row >= 0 && column >= 0 && row < static_cast<float>(g.rows) && column < static_cast<float>(g.columns))) return false;
    const size_t i = static_cast<size_t>(row) * static_cast<size_t>(g.columns) + static_cast<size_t>(column);
    return i < g.surface.size() && static_cast<Surface>(g.surface[i]) <= Surface::CROSSING && g.sure[i] > 127;
}

void join(const Surroundings& s, const RoadEdge& net, float side, RoadEdge& edge) {
    for (RoadEdge::Point& p : edge.points) {
        float y, sigma;
        if (!at(net, p.x, y, sigma)) continue;
        const float own = p.sigma, other = kNetScale * sigma, off = y - p.y;
        if (!(std::fabs(off) <= kSame * std::hypot(own, other))) continue;
        const float k = own * own / (own * own + other * other);
        p.y += k * off;
        p.sigma = own * std::sqrt(1 - k);
    }
    // Where the map ends the network goes on, but never across a side road.
    const auto good = [&](const RoadEdge::Point& p) {
        if (!(p.sigma < kSureAlone) || (s.ground && isRoad(*s.ground, p.x, p.y + side * kBeyond))) return false;
        return std::none_of(s.arms.begin(), s.arms.end(), [&](const RoadArm& a) { return a.y * side > 0 && std::hypot(a.x - p.x, a.y - p.y) < a.width / 2 + kMouth; });
    };
    RoadEdge all;
    const auto add = [&](RoadEdge::Point p, bool open, bool certain) {
        if (!certain && !all.points.empty()) {
            const RoadEdge::Point& before = all.points.back();
            if (p.x - before.x > kLongest || std::fabs(p.y - before.y) > kJump * (p.x - before.x)) all.open.back() = 1;
        }
        all.points.push_back(p);
        all.open.push_back(open);
    };
    const bool  none = edge.points.empty();
    const float first = none ? kInf : edge.points.front().x, last = none ? kInf : edge.points.back().x;
    const auto  more = [&](float from, float to) {
        for (const RoadEdge::Point& p : net.points) if (p.x > from && p.x < to && good(p)) add({p.x, p.y, kNetScale * p.sigma}, false, false);
    };
    more(-kInf, first - kApart);
    for (size_t i = 0; i < edge.points.size(); ++i) add(edge.points[i], i < edge.open.size() && edge.open[i], i > 0);
    more(last + kApart, kInf);
    edge.points.swap(all.points);
    edge.open.swap(all.open);
    if (!edge.points.empty()) edge.confidence = none ? net.confidence : std::max(edge.confidence, net.confidence);
}

} // namespace

void joinEdges(Surroundings& s, const RoadEdge& left, const RoadEdge& right) {
    join(s, left, -1, s.left);
    join(s, right, 1, s.right);
}

} // namespace miles
