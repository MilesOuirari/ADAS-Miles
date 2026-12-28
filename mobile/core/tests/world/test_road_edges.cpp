/// Edges of made-up roads, with and without lane lines, bends, noise, hidden ground and bad input.
#include "check.hpp"
#include "street.hpp"

using namespace miles;
using street::Drive;
using street::Street;

namespace {

/// Straight road from -left to +right, pavement, then grass.
Street straight(double left, double right, bool lines = false) {
    Street s;
    s.ground = [=](double u, double v) {
        if (v > -left && v < right) {
            const bool paint = lines && std::fabs(v + left / 2 - right / 2) < 0.08 && std::fmod(std::fabs(u), 9) < 3;
            return paint ? Surface::MARKING : Surface::ROAD;
        }
        return v > -left - 2 && v < right + 2 ? Surface::SIDEWALK : Surface::GREEN;
    };
    return s;
}

/// Sideways error of an edge at one distance; infinite if there is none.
float offAt(const RoadEdge& e, float x, float truth, float* sigma = nullptr) {
    for (size_t i = 0; i + 1 < e.points.size(); ++i) {
        const auto &a = e.points[i], &b = e.points[i + 1];
        if (e.open[i] || !(a.x <= x && x < b.x)) continue;
        const float k = (x - a.x) / (b.x - a.x);
        if (sigma) *sigma = a.sigma + k * (b.sigma - a.sigma);
        return a.y + k * (b.y - a.y) - truth;
    }
    return kInf;
}

/// A small road without a single line, seen by a camera that nods.
void smallRoad() {
    for (float half : {1.9f, 2.7f}) {
        const Street s = straight(half + 0.6, half - 0.6);
        Drive d(s);
        d.pitch_noise = 0.004f;
        d.label_noise = 0.02f;
        d.go(4);
        const auto m = d.map.current();
        CHECK(m != nullptr);
        if (!m) return;
        CHECK(m->t == d.t && m->left.confidence > 0.9f && m->right.confidence > 0.9f);
        CHECK(m->left.kind == EdgeKind::KERB && m->right.kind == EdgeKind::KERB);
        CHECK(m->left.points.size() == m->left.open.size());
        const float allowed[][2] = {{5, 0.15f}, {10, 0.2f}, {20, 0.35f}, {30, 0.7f}};
        for (const auto& a : allowed) {
            float sigma = 0;
            NEAR(offAt(m->left, a[0], -half - 0.6f, &sigma), 0, a[1]);
            NEAR(offAt(m->right, a[0], half - 0.6f), 0, a[1]);
            CHECK(sigma > 0.05f && sigma < 1.2f);
        }
        CHECK(m->arms.empty());
        for (const RoadEdge* e : {&m->left, &m->right}) for (size_t i = 0; i + 1 < e->points.size(); ++i) {
            CHECK(e->points[i + 1].x > e->points[i].x && !e->open[i]);
            CHECK(e->points[i + 1].sigma > 0.8f * e->points[i].sigma || e->points[i].x < 3);
        }
    }
}

/// The sigma of an edge grows with the distance and covers the real error.
void uncertainty() {
    const Street s = straight(4.5, 3, true);
    int inside = 0, all = 0;
    for (float pitch : {-0.004f, 0.004f}) {                       // the calibration is wrong all the time
        street::Eye eye;
        Drive d(s, eye);
        d.speed = 12;
        for (int i = 0; i < 40; ++i) { d.step(); d.feed(see(s, eye, d.car, pitch)); }
        const auto m = d.map.current();
        float near = 0, far = 0;
        for (float x : {5.0f, 10.0f, 20.0f, 30.0f}) {
            float sigma = kInf;
            const float off = offAt(m->right, x, 3, &sigma);
            all += 1;
            inside += std::fabs(off) < 2 * sigma;
            (x < 10 ? near : far) = sigma;
        }
        CHECK(far > 1.5f * near);
    }
    CHECK(inside >= all - 1);
}

/// A bend of 60 m: the edges bend with it.
void bend() {
    const double radius = 60;
    Street s;
    s.ground = [=](double u, double v) {
        const double off = radius - std::hypot(u, radius - v);    // to the right of our line, which turns right
        return off > -4.5 && off < 2.5 ? Surface::ROAD : Surface::GREEN;
    };
    Drive d(s);
    d.speed = 8;
    d.yaw_rate = static_cast<float>(d.speed / radius);
    d.go(6);
    const auto m = d.map.current();
    for (float x : {5.0f, 12.0f, 20.0f}) {
        const auto side = [&](double off) { return static_cast<float>(radius - std::sqrt((radius - off) * (radius - off) - x * x)); };
        NEAR(offAt(m->right, x, side(2.5)), 0, 0.5);
        NEAR(offAt(m->left, x, side(-4.5)), 0, 0.8);
    }
    CHECK(m->arms.empty());
    CHECK(m->left.kind == EdgeKind::GREEN);
}

/// A lorry hides everything ahead for two seconds: what was seen before stays, new ground stays unknown.
void hidden() {
    const Street s = straight(3.5, 3.5);
    Drive d(s);
    d.go(3);
    const float before = offAt(d.map.current()->right, 12, 3.5f);
    for (int i = 0; i < 10; ++i) {
        d.step();
        SceneLook l = see(s, d.eye(), d.car);
        for (int r = 0; r < l.rows; ++r) for (int c = 30; c < 130; ++c) if (r > 20 && r < 80) l.surface[static_cast<size_t>(r * l.columns + c)] = static_cast<uint8_t>(Surface::MOVING);
        d.feed(l);
    }
    const auto m = d.map.current();
    NEAR(before, 0, 0.2);
    NEAR(offAt(m->right, 12, 3.5f), 0, 0.3);
    for (const RoadEdge::Point& p : m->right.points) CHECK(std::fabs(p.y - 3.5f) < 1 + 2 * p.sigma);
}

/// A row of cars hides the kerb: standing it is the edge, driving with us it is not.
void rowOfCars() {
    for (const bool parked : {true, false}) {
        Street s = straight(3.5, 3.5);
        s.walls.push_back({20, 1.2, 120, 1.2, 0, 1.5f, Surface::MOVING});
        Drive d(s);
        while (d.car.u < 40) {
            d.tracks.clear();
            for (double u = 20; u < 120; u += 5) if (u > d.car.u + 3) {
                Track o;
                o.x = static_cast<float>(u - d.car.u - 1.7);
                o.y = 2.1f;
                o.vx = parked ? -d.speed : 0;
                d.tracks.push_back(o);
            }
            d.go(0.1);
        }
        const auto m = d.map.current();
        CHECK((m->right.kind == EdgeKind::PARKED) == parked);
        if (parked) NEAR(offAt(m->right, 20, 1.2f), 0, 0.6);
    }
}

/// Cells tell the surface below them: certain near us, nothing where nobody looked.
void ground() {
    const Street s = straight(3.5, 3.5, true);
    Drive d(s);
    d.go(3);
    const GroundMap& g = *d.map.current()->ground;
    CHECK(g.columns * g.rows == static_cast<int>(g.surface.size()) && g.surface.size() == g.sure.size());
    const auto at = [&](float x, float y, int& sure) {
        const float dx = x - g.x, dy = y - g.y, c = std::cos(g.heading), n = std::sin(g.heading);
        const int r = static_cast<int>((dx * c + dy * n) / g.cell), k = static_cast<int>((dy * c - dx * n) / g.cell);
        const size_t i = static_cast<size_t>(r * g.columns + k);
        sure = g.sure[i];
        return static_cast<Surface>(g.surface[i]);
    };
    int near = 0, far = 0, none = 0;
    const Surface road = at(8, 1.5f, near);
    CHECK(road == Surface::ROAD && near > 180);
    CHECK(at(8, 4.6f, near) == Surface::SIDEWALK);
    CHECK(at(10, -4.6f, near) == Surface::SIDEWALK && at(12, 9, near) == Surface::GREEN);
    at(8, 1.5f, near);
    at(45, 1.5f, far);
    CHECK(far < near);
    CHECK(at(2, 20, none) == Surface::OTHER && none == 0);        // beside the picture
}

/// The state moves with the car between two looks.
void moving() {
    const Street s = straight(3.5, 3.5);
    Drive d(s);
    d.go(2);
    Surroundings a = *d.map.current();
    advance(a, 10, 0.2f, 0.5f);
    d.yaw_rate = 0.2f;
    for (int i = 0; i < 5; ++i) { d.step(); d.map.update(d.t, d.eye().cam, d.eye().pose, d.ego(), {}, {}, {}); }
    const auto m = d.map.current();
    NEAR(a.t, m->t, 1e-6);
    // `d` turned half a step later because the rate only began then.
    for (float x : {6.0f, 15.0f}) NEAR(offAt(a.right, x, 0) - offAt(m->right, x, 0), 0, 0.35);
    NEAR(a.ground->heading, m->ground->heading, 0.02);
}

/// Bad input ends in "nothing known", never in a wrong map.
void nonsense() {
    const Street s = straight(3.5, 3.5);
    Drive d(s);
    CHECK(d.map.current() == nullptr);
    d.go(1);
    CHECK(d.map.current() != nullptr);
    EgoMotion e = d.ego();
    e.speed_sigma = kInf;
    d.map.update(d.t + 0.1, d.eye().cam, d.eye().pose, e, {}, {}, {});
    CHECK(d.map.current() == nullptr);                            // speed not known: where we are is not known
    d.t += 1;
    d.go(1);
    CHECK(d.map.current() != nullptr);
    d.t += 10;                                                    // a long pause: all is forgotten
    d.look();
    CHECK(d.map.current() != nullptr);
    if (d.map.current()) for (const RoadEdge::Point& p : d.map.current()->left.points) CHECK(p.x > 1);
    SceneLook l = see(s, d.eye(), d.car);
    l.surface.resize(5);
    d.t += 0.1;
    d.feed(l);
    CHECK(d.map.current() != nullptr);
    l = see(s, d.eye(), d.car);
    for (uint8_t& v : l.surface) v = 250;
    l.lights = {{{NAN, 0, 10, INFINITY}, NAN, LightColour::RED, 2}, {{5, 5, 5, 5}, 1, LightColour::RED, 1}};
    for (int i = 0; i < 20; ++i) { d.t += 0.1; d.feed(l); }
    CHECK(d.map.current()->things.empty());
    CameraPose none;
    d.map.update(d.t + 0.1, d.eye().cam, none, d.ego(), {}, {}, see(s, d.eye(), d.car));
    CHECK(d.map.current() != nullptr);
    d.map.reset();
    CHECK(d.map.current() == nullptr);
}

/// The road network as second source of the edges.
void joined() {
    const auto line = [](float from, float to, float y, float sigma) {
        RoadEdge e;
        for (float x = from; x <= to; x += 2) { e.points.push_back({x, y, sigma}); e.open.push_back(0); }
        e.confidence = 0.8f;
        return e;
    };
    const auto one = [](const RoadEdge& map, const RoadEdge& net, const Surroundings& around = {}) {
        Surroundings s = around;
        s.right = map;
        joinEdges(s, {}, net);
        CHECK(s.left.points.empty() && s.right.points.size() == s.right.open.size());
        return s.right;
    };
    const auto last = [](const RoadEdge& e) { return e.points.empty() ? 0.0f : e.points.back().x; };
    // Both mean the same edge: in between, and better than each.
    RoadEdge e = one(line(6, 30, 2, 0.3f), line(6, 60, 2.4f, 0.3f));
    CHECK(e.points[4].y > 2.1f && e.points[4].y < 2.3f && e.points[4].sigma < 0.3f);
    CHECK(last(e) > 58);
    for (size_t i = 0; i < e.open.size(); ++i) CHECK(e.open[i] == 0);
    // They contradict each other: the map stays as it is.
    e = one(line(6, 30, 2, 0.2f), line(6, 30, 5, 0.3f));
    CHECK(e.points.size() == 13);
    for (const RoadEdge::Point& p : e.points) NEAR(p.y, 2, 1e-4);
    // No edge on the map: only what the network is sure of.
    CHECK(one({}, line(6, 40, 3, 0.4f)).points.size() == 18);
    CHECK(one({}, line(6, 40, 3, 1.0f)).points.empty());
    // A gap of the map stays one, and so does the mouth of a side road behind the end of its edge.
    RoadEdge gap = line(6, 30, 2, 0.3f);
    gap.open[5] = 1;
    e = one(gap, line(6, 30, 2, 0.3f));
    CHECK(e.points.size() == 13 && e.open[5] == 1);
    Surroundings side;
    RoadArm arm;
    arm.x = 40; arm.y = 2; arm.width = 6; arm.heading = 1.5f;
    side.arms.push_back(arm);
    e = one(line(6, 30, 2, 0.3f), line(6, 60, 2, 0.3f), side);
    bool open = false;
    for (size_t i = 0; i < e.points.size(); ++i) {
        CHECK(std::fabs(e.points[i].x - 40) > 4.9f);
        open = open || (e.points[i].x < 40 && e.open[i]);
    }
    CHECK(open && last(e) > 58);
    // The same for a road on the ground that is not known as a side road yet.
    Street s;
    s.ground = [](double u, double v) { return (v > -5 && v < 1.75) || (u > 36 && u < 42 && v > 0) ? Surface::ROAD : Surface::SIDEWALK; };
    Drive d(s);
    d.go(2);
    Surroundings now = *d.map.current();
    now.arms.clear();
    now.right = {};
    joinEdges(now, {}, line(4, 40, 1.75f, 0.3f));
    int across = 0;
    for (const RoadEdge::Point& p : now.right.points) across += p.x > 36.5f - 20 && p.x < 41.5f - 20;
    CHECK(across == 0 && now.right.points.size() > 8);
}

} // namespace

int main() {
    smallRoad();
    uncertainty();
    bend();
    hidden();
    rowOfCars();
    ground();
    moving();
    nonsense();
    joined();
    return REPORT();
}
