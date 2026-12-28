/// What the camera view draws must lie on what the picture shows.
#include "check.hpp"
#include "miles/overlay.hpp"
#include "miles/road.hpp"

using namespace miles;

namespace {

constexpr float kW = 1280, kH = 720;

/// A camera 1.3 m high, a little to the left of the middle and tilted.
LiveState scene() {
    LiveState s;
    s.t = 10;
    s.cam = {1280, 720, 1000, 1000, 640, 360};
    s.pose.pitch = 0.03f; s.pose.yaw = 0.02f; s.pose.height = 1.3f;
    s.pose.valid = true;
    s.lens_to_bumper = 1.6f; s.lens_offset = -0.3f;
    s.ego.speed = 10;
    s.perf.age = 0.1f;
    return s;
}

/// A car whose middle is `x` ahead of the lens and `y` right of our middle, with the rectangle that it fills in the picture.
Track car(const LiveState& s, float x, float y, float heading) {
    Track o;
    o.id = 1;
    o.heading = heading; o.heading_sigma = 0.1f;
    o.body = {2.2f, 0.4f, 4.4f, 1.8f, 1.5f};
    o.x = x - s.lens_to_bumper - o.body.ahead;
    o.y = y - o.body.right;
    const RoadView view{s.cam, s.pose, 0};
    o.box = {1e9f, 1e9f, -1e9f, -1e9f};
    for (int i = 0; i < 8; ++i) {
        const float a = i & 1 ? 2.2f : -2.2f, b = i & 2 ? 0.9f : -0.9f;
        float u, v;
        if (!view.toPixel(x + std::cos(heading) * a - std::sin(heading) * b, y - s.lens_offset + std::sin(heading) * a + std::cos(heading) * b, i & 4 ? 1.5f : 0, u, v)) continue;
        o.box = {std::min(o.box.x0, u), std::min(o.box.y0, v), std::max(o.box.x1, u), std::max(o.box.y1, v)};
    }
    return o;
}

void bodies() {
    LiveState s = scene();
    s.tracks = {car(s, 15, 1, 0.3f), car(s, 30, -4, 3.0f), car(s, 20, 3, 1.5f)};
    const Overlay o = overlay(s);
    CHECK(o.bodies.size() == 3);
    for (size_t i = 0; i < o.bodies.size(); ++i) {
        const Overlay::Body& b = o.bodies[i];
        const Box& box = s.tracks[i].box;
        CHECK(b.solid && b.sure);
        float u0 = 9, u1 = -9, v0 = 9, v1 = -9;
        for (const Overlay::Spot& p : b.corners) { u0 = std::min(u0, p.u); u1 = std::max(u1, p.u); v0 = std::min(v0, p.v); v1 = std::max(v1, p.v); }
        NEAR(u0 * kW, box.x0, 0.6); NEAR(u1 * kW, box.x1, 0.6); NEAR(v0 * kH, box.y0, 0.6); NEAR(v1 * kH, box.y1, 0.6);
        for (int k = 0; k < 4; ++k) CHECK(b.corners[k].v > b.corners[k + 4].v);           // the roof is above
    }
    // The arrow points away from us for the car ahead, towards us for the oncoming one and to the right for the crossing one.
    CHECK(o.bodies[0].arrow[1].v < o.bodies[0].arrow[0].v && o.bodies[1].arrow[1].v > o.bodies[1].arrow[0].v);
    CHECK(o.bodies[2].arrow[1].u > o.bodies[2].arrow[0].u + 0.03f);

    // The place has moved on since the picture: the box still fills the rectangle.
    s.tracks[0].x -= 0.8f;
    const Overlay later = overlay(s);
    NEAR(later.bodies[0].corners[0].u, o.bodies[0].corners[0].u, 0.01);

    // What is not known is not drawn.
    s.tracks[0].heading_sigma = kInf;
    s.tracks[1].body.length = 0;
    s.tracks[2].heading_sigma = 0.5f;
    Overlay q = overlay(s);
    CHECK(!q.bodies[0].solid && !q.bodies[1].solid && q.bodies[2].solid && !q.bodies[2].sure);
    s.tracks[2].heading_sigma = 1.57f;                                                     // how it stands, but not which end is the front
    CHECK(!overlay(s).bodies[2].solid && !overlay(s).bodies[2].sure);
    s.tracks[2].heading_sigma = 0.1f;
    s.tracks[2].box = {100, 100, 900, 140};                                               // nothing that a car can fill
    CHECK(!overlay(s).bodies[2].solid);
    s.tracks[2] = car(s, 0.5f, 0, 0);
    CHECK(!overlay(s).bodies[2].solid);                                                    // beside us
    s.pose.valid = false;
    CHECK(overlay(s).bodies.empty());
    s = scene();
    s.cam = {};
    CHECK(overlay(s).bodies.empty() && overlay(s).lights.empty());
}

void street() {
    LiveState s = scene();
    auto a = std::make_shared<Surroundings>();
    a->t = 9.5;                                    // 0.4 s before the picture: 4 m less by now
    Thing light;
    light.kind = ThingKind::TRAFFIC_LIGHT;
    light.x = 34; light.y = 4; light.bottom = 2.4f; light.height = 3.4f; light.width = 0.35f;
    light.confidence = 0.9f; light.colour = LightColour::RED; light.ours = true;
    light.sight = {0.01f, -0.02f, 1.2f};            // seen a little beside and above its place, and larger
    a->things = {light, light, light, light, light};
    a->things[1].x = 24; a->things[1].colour = LightColour::UNKNOWN;
    a->things[2].confidence = 0.1f;
    a->things[3].kind = ThingKind::SIGN;
    a->things[4].sight = {};                        // hidden in this picture
    a->right.confidence = 0.9f;
    for (float x = -6; x < 70; x += 2) { a->right.points.push_back({x, 3, x < 40 ? 0.1f : 2.0f}); a->right.open.push_back(x == 12); }
    a->left = a->right;
    a->left.confidence = 0.1f;
    s.around = a;
    const Overlay o = overlay(s);
    CHECK(o.lights.size() == 2 && o.left.empty() && o.right.size() > 15 && o.right.size() <= 24);
    if (o.lights.size() < 2) return;
    CHECK(!o.lights[0].sure && o.lights[1].sure && o.lights[1].colour == LightColour::RED && o.lights[1].ours);
    const RoadView view{s.cam, s.pose, 0};
    float u, v;
    CHECK(view.toPixel(30, 4.3f, 2.9f, u, v));
    NEAR(0.5f * (o.lights[1].box.x0 + o.lights[1].box.x1) * kW, u + 10, 1);
    NEAR(0.5f * (o.lights[1].box.y0 + o.lights[1].box.y1) * kH, v - 20, 1);
    NEAR(o.lights[1].box.height() * kH, 1.2 * 1000 / 30, 0.2);
    NEAR(o.lights[1].box.width() * kW, 1.2 * 0.35 * 1000 / 30, 0.2);
    int open = 0;
    for (size_t i = 0; i < o.right.size(); ++i) {
        open += o.right[i].open;
        CHECK(i == 0 || o.right[i].at.v < o.right[i - 1].at.v);
    }
    CHECK(open == 1 && o.right.front().sure > 0.7f && o.right.back().sure < 0.1f);
}

} // namespace

int main() {
    bodies();
    street();
    return REPORT();
}
