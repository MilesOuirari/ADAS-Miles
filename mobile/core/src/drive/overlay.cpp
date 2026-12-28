#include "miles/overlay.hpp"
#include "miles/road.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float kSureTurn   = 0.35f;        ///< Direction of a vehicle, one standard deviation [rad]
constexpr float kSurePerson = 0.6f;
constexpr float kFront      = 1.0f;         ///< From here on nobody knows which end is the front: a solid box with a front and an arrow would claim it
constexpr float kShown      = 0.3f;         ///< Confidence from which something is drawn
constexpr float kSure       = 0.6f;
constexpr float kEdgeFrom   = 3.0f, kEdgeTo = 45.0f;       ///< Edges further away are only guessed [m]
constexpr float kAcross     = 1.0f;         ///< An edge that may lie this far off is as good as unknown [m]

/// The box on the road, drawn so that it fills the measured rectangle.
Overlay::Body body(const Track& o, const RoadView& view, const LiveState& s, float w, float h) {
    Overlay::Body b;
    if (!(o.body.length > 0) || !std::isfinite(o.heading) || !(o.heading_sigma < kFront) || !(o.box.width() > 1) || !(o.box.height() > 1)) return b;
    const float cs = std::cos(o.heading), sn = std::sin(o.heading), l = 0.5f * o.body.length, across = 0.5f * o.body.width;
    const float x = o.x + o.body.ahead + s.lens_to_bumper, y = o.y + o.body.right - s.lens_offset;
    const auto pixel = [&](float ahead, float right, float up, Overlay::Spot& p) { return view.toPixel(x + cs * ahead - sn * right, y + sn * ahead + cs * right, up, p.u, p.v); };
    const float corners[4][2] = {{-l, -across}, {-l, across}, {l, across}, {l, -across}};
    Box all{1e9f, 1e9f, -1e9f, -1e9f};
    for (int i = 0; i < 8; ++i) {
        Overlay::Spot& p = b.corners[i];
        if (!pixel(corners[i % 4][0], corners[i % 4][1], i < 4 ? 0 : o.body.height, p)) return b;
        all = {std::min(all.x0, p.u), std::min(all.y0, p.v), std::max(all.x1, p.u), std::max(all.y1, p.v)};
    }
    if (!pixel(l, 0, 0, b.arrow[0]) || !pixel(l + std::max(1.0f, 0.35f * o.body.length), 0, 0, b.arrow[1])) return b;
    // The place is newer than the rectangle, and a little wrong. A rectangle that the edge of the picture cuts says less than the place.
    const bool cut = o.box.x0 < 0.005f * w || o.box.x1 > 0.995f * w || o.box.y1 > 0.995f * h || o.box.y0 < 0.005f * h;
    const float a = o.box.width() / all.width(), c = o.box.height() / all.height();
    if (!cut && (a < 0.5f || a > 2 || c < 0.5f || c > 2)) return b;      // they do not belong together
    const auto fit = [&](Overlay::Spot& p) {
        if (!cut) { p.u = o.box.x0 + a * (p.u - all.x0); p.v = o.box.y0 + c * (p.v - all.y0); }
        p.u /= w;
        p.v /= h;
    };
    for (Overlay::Spot& p : b.corners) fit(p);
    for (Overlay::Spot& p : b.arrow) fit(p);
    b.solid = true;
    b.sure = o.heading_sigma < (o.cls == ObjClass::PERSON ? kSurePerson : kSureTurn);
    return b;
}

} // namespace

Overlay overlay(const LiveState& s) {
    Overlay out;
    if (s.cam.width < 1 || s.cam.height < 1 || !(s.cam.fx > 0) || !s.pose.valid) return out;
    const RoadView view{s.cam, s.pose, std::isfinite(s.ego.pitch_offset) ? s.ego.pitch_offset : 0};
    const float w = static_cast<float>(s.cam.width), h = static_cast<float>(s.cam.height);
    for (const Track& o : s.tracks) out.bodies.push_back(body(o, view, s, w, h));
    if (!s.around) return out;

    // Where everything was when the picture was taken.
    Surroundings around = *s.around;
    around.ground.reset();
    const double age = std::isfinite(s.perf.age) ? static_cast<double>(s.perf.age) : 0;
    advance(around, s.ego.speed, s.ego.yaw_rate, static_cast<float>(s.t - age - around.t));
    std::sort(around.things.begin(), around.things.end(), [](const Thing& a, const Thing& b) { return a.x < b.x; });
    for (const Thing& o : around.things) {
        // Only what the picture shows gets a box, and where the picture shows it: the place on the road is less exact.
        if (o.kind != ThingKind::TRAFFIC_LIGHT || o.confidence < kShown || o.x < 2 || !(o.sight.height > 0)) continue;
        Overlay::Light l;
        float u, v;
        if (!view.toPixel(o.x, o.y - s.lens_offset, 0.5f * (o.bottom + o.height), u, v)) continue;
        u += s.cam.fx * o.sight.right;
        v += s.cam.fy * o.sight.down;
        const float up = 0.5f * o.sight.height * s.cam.fy / o.x, across = up * o.width / std::max(0.1f, o.height - o.bottom);
        l.box = {(u - across) / w, (v - up) / h, (u + across) / w, (v + up) / h};
        if (l.box.x1 < 0 || l.box.x0 > 1 || l.box.y1 < 0 || l.box.y0 > 1) continue;
        l.colour = o.colour;
        l.ours = o.ours;
        l.sure = o.confidence >= kSure && o.colour != LightColour::UNKNOWN;
        out.lights.push_back(l);
    }
    for (int side = 0; side < 2; ++side) {
        const RoadEdge& e = side ? around.right : around.left;
        if (e.confidence < kShown) continue;
        for (size_t i = 0; i < e.points.size(); ++i) {
            const RoadEdge::Point& p = e.points[i];
            Overlay::Edge q;
            if (p.x < kEdgeFrom || p.x > kEdgeTo || !view.toPixel(p.x, p.y - s.lens_offset, 0, q.at.u, q.at.v)) continue;
            q.at.u /= w;
            q.at.v /= h;
            q.sure = e.confidence * std::clamp(1 - p.sigma / kAcross, 0.0f, 1.0f);
            q.open = i < e.open.size() && e.open[i];
            (side ? out.right : out.left).push_back(q);
        }
    }
    return out;
}

} // namespace miles
