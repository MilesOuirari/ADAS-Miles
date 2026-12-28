/// Ground, standing things, road edges and marks between two looks of the scene network: calm, honest, never stale.
#include "../../src/view/scene.hpp"
#include "../../src/view/street.hpp"
#include "../../tools/view/streets.hpp"
#include "check.hpp"
#include <algorithm>
#include <random>

using namespace miles;
using namespace miles::view;

namespace {

constexpr float kPicture = 1.0f / 60;
constexpr float kRight = 1.5707963f;

/// Shows states one after the other, as the display does.
struct Player {
    Scene  scene;
    Street street;
    void show(const LiveState* s, float dt = kPicture) { scene.update(s, dt); street.update(s, scene, dt); }
    /// `at(t)` gives the state; starts at `from`.
    template <class At, class Each>
    void run(double from, float seconds, At at, Each each) {
        const int n = static_cast<int>(seconds / kPicture + 0.5f);
        for (int i = 0; i < n; ++i) {
            const LiveState s = at(from + i * static_cast<double>(kPicture));
            show(&s);
            each(s);
        }
    }
    template <class At> void run(double from, float seconds, At at) { run(from, seconds, at, [](const LiveState&) {}); }
};

/// A standing car that has just seen `s`.
LiveState standing(double t, Surroundings s) {
    LiveState l;
    l.t = t;
    s.t = t;
    l.around = std::make_shared<const Surroundings>(std::move(s));
    return l;
}
auto keep(const Surroundings& s) { return [s](double t) { return standing(t, s); }; }

Thing thing(ThingKind kind, float x, float y, float heading = 0, float confidence = 0.9f) {
    Thing t;
    t.id = 7;
    t.kind = kind;
    t.x = x; t.y = y; t.heading = heading;
    t.confidence = confidence;
    return t;
}
Surroundings with(std::initializer_list<Thing> things) { Surroundings s; s.things = things; return s; }

/// A field in which `what(x, y)` of the vehicle frame says how the ground is.
template <class What>
std::shared_ptr<GroundMap> field(float heading, What what, uint8_t sure = 230) {
    auto g = std::make_shared<GroundMap>();
    g->rows = 200; g->columns = 120;
    g->heading = heading;
    const float c = std::cos(heading), s = std::sin(heading), side = 0.5f * g->cell * static_cast<float>(g->columns);
    g->x = -10 * c + side * s; g->y = -10 * s - side * c;
    static uint32_t version = 0;
    g->version = ++version;
    for (int r = 0; r < g->rows; ++r) for (int k = 0; k < g->columns; ++k) {
        const float u = (static_cast<float>(r) + 0.5f) * g->cell, v = (static_cast<float>(k) + 0.5f) * g->cell;
        const Surface w = what(g->x + c * u - s * v, g->y + s * u + c * v);
        g->surface.push_back(static_cast<uint8_t>(w));
        g->sure.push_back(w == Surface::OTHER ? uint8_t{0} : sure);
    }
    return g;
}

/// Shares at a place as the shader reads them: between the middles of four cells.
struct Shares { float road, drive, paved, seen; };
Shares sharesAt(const GroundField& f, V2 p) {
    const V2 d = p - f.corner();
    const float c = std::cos(f.heading()), s = std::sin(f.heading());
    const float r = (c * d.x + s * d.y) / f.cell() - 0.5f, k = (c * d.y - s * d.x) / f.cell() - 0.5f;
    const int r0 = static_cast<int>(std::floor(r)), k0 = static_cast<int>(std::floor(k));
    float out[4] = {};
    for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) {
        const int rr = std::clamp(r0 + i, 0, f.rows() - 1), kk = std::clamp(k0 + j, 0, f.columns() - 1);
        const float w = (i ? r - static_cast<float>(r0) : 1 - r + static_cast<float>(r0)) * (j ? k - static_cast<float>(k0) : 1 - k + static_cast<float>(k0));
        for (size_t n = 0; n < 4; ++n) out[n] += w * static_cast<float>(f.shares()[4 * static_cast<size_t>(rr * f.columns() + kk) + n]) / 255.0f;
    }
    return {out[0], out[1], out[2], out[3]};
}
/// Where the share of road crosses one half on the way from `a` to `b`; -1 if it does not.
float crossing(const GroundField& f, V2 a, V2 b) {
    const float way = length2(b - a);
    float last = sharesAt(f, a).road;
    for (float t = 0.02f; t < way; t += 0.02f) {
        const float now = sharesAt(f, a + (t / way) * (b - a)).road;
        if ((last - 0.5f) * (now - 0.5f) <= 0) return t;
        last = now;
    }
    return -1;
}

// ─── Ground ────────────────────────────────────────────────────────────
void borders() {
    // Cells of 40 cm across a road that runs at an angle to them: the border has no steps.
    for (const float turned : {0.0f, 0.07f, 0.3f}) {
        Surroundings s;
        s.ground = field(turned, [](float, float y) { return std::fabs(y) < 3 ? Surface::ROAD : Surface::SIDEWALK; });
        Player p;
        p.run(0, 2, keep(s));
        const GroundField& f = p.street.ground();
        float worst = 0, step = 0, last = -1;
        for (float x = 3; x < 40; x += 0.1f) {
            const float at = crossing(f, {x, 1}, {x, 5});
            worst = std::max(worst, std::fabs(at - 2));
            if (last >= 0) step = std::max(step, std::fabs(at - last));
            last = at;
        }
        CHECK(worst < 0.24f);
        CHECK(step < 0.06f);
        CHECK(sharesAt(f, {20, 0}).road > 0.98f && sharesAt(f, {20, 5}).road < 0.02f && sharesAt(f, {20, 5}).paved > 0.98f);
    }
}

void borderToTheUnknown() {
    // A road that ends because nobody has looked there does not get a border: only the certainty fades.
    Surroundings s;
    s.ground = field(0, [](float x, float y) { return x > 25 || std::fabs(y) > 8 ? Surface::OTHER : std::fabs(y) < 3 ? Surface::ROAD : Surface::GREEN; });
    Player p;
    p.run(0, 2, keep(s));
    const GroundField& f = p.street.ground();
    CHECK(sharesAt(f, {24.9f, 0}).road > 0.95f && sharesAt(f, {24.9f, 0}).seen < 0.75f && sharesAt(f, {25.4f, 0}).seen < 0.4f);
    CHECK(sharesAt(f, {27, 0}).seen < 0.02f);
    CHECK(sharesAt(f, {10, 0}).seen > 0.85f);
    CHECK(sharesAt(f, {10, 6}).road < 0.02f && sharesAt(f, {10, 6}).paved < 0.02f);
    CHECK(f.roadAt({10, 0}) > 0.85f && f.roadAt({40, 0}) == 0 && f.roadAt({-500, 3}) == 0);
    // Things on the ground say nothing about it.
    s.ground = field(0, [](float x, float) { return x < 15 ? Surface::MOVING : Surface::ROAD; });
    Player q;
    q.run(0, 1, keep(s));
    CHECK(sharesAt(q.street.ground(), {8, 0}).seen < 0.02f && sharesAt(q.street.ground(), {20, 0}).road > 0.95f);
}

void groundStandsStill() {
    // Points on the road and beside it keep their share while we drive over them, also when the field moves on or is laid anew.
    const StreetMaker m = streetNamed("junction-green");
    Player p;
    p.run(10, 1.0f, [&](double t) { return m.at(t); });
    const auto look = [&](double t, V2 place) {
        const float way = 9.0f * static_cast<float>(t - 10);
        return sharesAt(p.street.ground(), {place.x - way, place.y});
    };
    const V2 places[] = {{20, 0}, {24, -1}, {30, 4}, {20, 3.4f}, {30, -8}};
    float worst = 0;
    Shares last[5];
    for (int k = 0; k < 5; ++k) last[k] = look(11.0 - static_cast<double>(kPicture), places[k]);
    p.run(11, 0.9f, [&](double t) { return m.at(t); }, [&](const LiveState& s) {
        for (int k = 0; k < 5; ++k) {
            const Shares now = look(s.t, places[k]);
            worst = std::max(worst, std::fabs(now.road - last[k].road));
            last[k] = now;
        }
    });
    CHECK(worst < 0.06f);

    // The same road in a field that is laid anew in another direction, from one picture to the next.
    const auto road = [](float, float y) { return std::fabs(y) < 3 ? Surface::ROAD : Surface::GREEN; };
    Surroundings a, b;
    a.ground = field(0.3f, road);
    b.ground = field(-0.1f, road);
    Player q;
    q.run(0, 1, keep(a));
    Shares before[3];
    const V2 at[] = {{10, 0}, {15, 6}, {25, -2}};
    for (int k = 0; k < 3; ++k) before[k] = sharesAt(q.street.ground(), at[k]);
    float change = 0;
    q.run(1, 0.5f, keep(b), [&](const LiveState&) { for (int k = 0; k < 3; ++k) change = std::max(change, std::fabs(sharesAt(q.street.ground(), at[k]).road - before[k].road)); });
    CHECK(change < 0.1f);
}

void newLooksReplaceOldOnesGradually() {
    // One wrong look between good ones hardly shows; what stays is there after a second.
    const auto left = [](float, float y) { return y < 2 ? Surface::ROAD : Surface::GREEN; };
    const auto wide = [](float, float y) { return y < 6 ? Surface::ROAD : Surface::GREEN; };
    Surroundings a, b;
    a.ground = field(0, left);
    b.ground = field(0, wide);
    Player p;
    p.run(0, 1, keep(a));
    p.run(1, 0.1f, keep(b));
    const float once = sharesAt(p.street.ground(), {15, 4}).road;
    CHECK(once > 0.02f && once < 0.40f);
    p.run(1.1, 1.5f, keep(b));
    CHECK(sharesAt(p.street.ground(), {15, 4}).road > 0.95f);
    // Without any map it goes, and its shape stays what it was until then.
    const auto none = keep({});
    p.run(2.6, 0.25f, none);
    CHECK(sharesAt(p.street.ground(), {15, 4}).road > 0.95f && sharesAt(p.street.ground(), {15, 4}).seen < 0.7f);
    p.run(2.85, 3, none);
    CHECK(p.street.ground().empty());
}

void carParks() {
    // The networks cannot tell them from roads: what is called one is not shown.
    Surroundings s;
    s.ground = field(0, [](float, float y) { return y > 4 ? Surface::PARKING : Surface::ROAD; });
    Player p;
    p.run(0, 1.5f, keep(s));
    CHECK(sharesAt(p.street.ground(), {10, 8}).seen < 0.02f && sharesAt(p.street.ground(), {10, 0}).seen > 0.8f);
}

void belowOurCar() {
    // The camera sees the road from 6 m on: it reaches back to us, in the width of our car and no further.
    const auto shares = [](Surface ahead, float from, V2 at) {
        Surroundings s;
        s.ground = field(0.1f, [&](float x, float y) { return x < from || std::fabs(y) > 9 ? Surface::OTHER : ahead; });
        Player p;
        p.run(0, 1.5f, keep(s));
        return sharesAt(p.street.ground(), at);
    };
    CHECK(shares(Surface::ROAD, 6, {3, 0}).road > 0.95f && shares(Surface::ROAD, 6, {3, 0}).seen > 0.4f && shares(Surface::ROAD, 6, {-2, 0}).seen > 0.3f);
    CHECK(shares(Surface::ROAD, 6, {1, 4}).seen < 0.02f && shares(Surface::ROAD, 6, {1, -4}).seen < 0.02f && shares(Surface::ROAD, 6, {-8, 0}).seen < 0.02f);
    CHECK(shares(Surface::GREEN, 6, {3, 0}).seen < 0.02f);                       // only a road goes on
    // What we stand on is no pavement, whatever the map kept from a look some seconds ago.
    Surroundings s;
    s.ground = field(0, [](float x, float y) { return x < 1 && std::fabs(y) < 6 ? Surface::SIDEWALK : Surface::ROAD; });
    Player p;
    p.run(0, 1.5f, keep(s));
    CHECK(sharesAt(p.street.ground(), {-2, 0}).road > 0.9f && sharesAt(p.street.ground(), {-2, 3.6f}).road < 0.1f);
    CHECK(shares(Surface::ROAD, 16, {3, 0}).seen < 0.02f && shares(Surface::ROAD, 16, {10, 0}).seen < 0.02f);   // too far to know
}

void mouthsOfSideRoads() {
    // The camera has not looked into the side road yet: the arm continues it for a few metres.
    const auto straight = [](float x, float y) { return std::fabs(y) < 3 && x < 40 ? Surface::ROAD : y > 3 && std::fabs(x - 15) < 2.6f ? Surface::OTHER : Surface::GREEN; };
    Surroundings s;
    s.ground = field(0, straight);
    Player without;
    without.run(0, 1, keep(s));
    s.arms = {{15, 3, kRight, 5, 0.9f}};
    Player p;
    p.run(0, 1, keep(s));
    CHECK(sharesAt(without.street.ground(), {15, 6}).seen < 0.1f);
    CHECK(sharesAt(p.street.ground(), {15, 6}).road > 0.9f && sharesAt(p.street.ground(), {15, 6}).seen > 0.4f);
    CHECK(sharesAt(p.street.ground(), {15, 15}).seen < 0.1f);                   // but not for ever
    CHECK(sharesAt(p.street.ground(), {21, 6}).road < 0.1f);
    s.arms[0].confidence = 0.1f;
    Player vague;
    vague.run(0, 1, keep(s));
    CHECK(sharesAt(vague.street.ground(), {15, 6}).seen < 0.1f);
}

// ─── Road edges ────────────────────────────────────────────────────────
RoadEdge edgeAt(float y, float sigma = 0.1f, float open_from = 1e9f, float open_to = 1e9f) {
    RoadEdge e;
    e.kind = EdgeKind::KERB;
    e.confidence = 0.9f;
    for (float x = -6; x < 50; x += 2) {
        e.points.push_back({x, y, sigma});
        e.open.push_back(x >= open_from && x < open_to);
    }
    return e;
}
/// Weight and place of the drawn line at `x`.
struct Drawn { float weight = 0, y = 0; };
Drawn edgeNear(const Street& s, int side, float x) {
    const EdgeLine& l = s.edge(side).line;
    for (size_t i = 0; i + 1 < l.points.size(); ++i)
        if (l.points[i].at.x <= x && l.points[i + 1].at.x > x) return {l.weight(i), l.points[i].at.y};
    return {};
}

void edges() {
    // The measured edge wins over cells that are wrong by half a metre.
    Surroundings s;
    s.ground = field(0, [](float, float y) { return y > -3 && y < 3.6f ? Surface::ROAD : Surface::GREEN; });
    s.right = edgeAt(3.0f, 0.1f, 20, 26);
    Player p;
    p.run(0, 1, keep(s));
    NEAR(1 + crossing(p.street.ground(), {10, 1}, {10, 5}), 3.0, 0.06);
    NEAR(1 + crossing(p.street.ground(), {23, 1}, {23, 5}), 3.6, 0.1);            // across a mouth the cells decide
    CHECK(edgeNear(p.street, 1, 10).weight > 0.95f);
    CHECK(edgeNear(p.street, 1, 23).weight == 0);
    CHECK(edgeNear(p.street, 1, 36).weight > 0.95f);
    CHECK(p.street.edge(0).line.points.empty());

    // Cells between the edge and the real border: what follows further out, no strip of pavement that nobody saw.
    const auto beside = [](Surface next, float at) {
        Surroundings u;
        u.ground = field(0, [&](float, float y) { return y > -3 && y < 4.0f ? Surface::ROAD : next; });
        u.right = edgeAt(3.0f, 0.1f);
        Player q;
        q.run(0, 1, keep(u));
        return sharesAt(q.street.ground(), {10, at});
    };
    for (const float at : {3.5f, 3.8f, 4.2f}) {
        CHECK(beside(Surface::GREEN, at).road < 0.25f && beside(Surface::GREEN, at).paved < 0.25f);
        CHECK(beside(Surface::SIDEWALK, at).road < 0.25f && beside(Surface::SIDEWALK, at).drive < 0.25f && beside(Surface::SIDEWALK, at).paved > 0.9f);
        CHECK(beside(Surface::ROAD, at).drive > 0.9f);                          // asphalt that goes on is no pavement
    }

    CHECK(beside(Surface::ROAD, 3.7f).road < 0.25f);

    // A single cell of pavement before the grass is the kerb stone, three of them are a pavement.
    for (const float turn : {0.0f, 0.3f}) for (const float wide : {0.4f, 1.2f}) {
        Surroundings u;
        u.ground = field(turn, [&](float, float y) { return std::fabs(y) < 4.0f ? Surface::ROAD : std::fabs(y) < 4.0f + wide ? Surface::SIDEWALK : Surface::GREEN; });
        Player q;
        q.run(0, 1, keep(u));
        float strip = 0;
        for (float x = 6; x < 20; x += 0.5f) { const Shares h = sharesAt(q.street.ground(), {x, 4.0f + 0.5f * wide}); strip = std::max(strip, h.paved - h.road); }
        CHECK(wide > 1 ? strip > 0.4f : strip < 0.2f);
    }

    // It follows a new measurement without a jump.
    s.right = edgeAt(3.5f);
    float last = edgeNear(p.street, 1, 10).y, step = 0;
    p.run(1, 1.5f, keep(s), [&](const LiveState&) { const float y = edgeNear(p.street, 1, 10).y; step = std::max(step, std::fabs(y - last)); last = y; });
    CHECK(step < 0.05f);
    NEAR(last, 3.5, 0.03);

    // What is not sure is paler, and more than a metre of doubt is not shown at all.
    const auto weight = [](float sigma, float confidence) {
        Surroundings u;
        u.right = edgeAt(3, sigma);
        u.right.confidence = confidence;
        Player q;
        q.run(0, 1.5f, keep(u));
        return edgeNear(q.street, 1, 10).weight;
    };
    CHECK(weight(0.2f, 0.9f) > 0.95f);
    CHECK(weight(0.8f, 0.9f) > 0.2f && weight(0.8f, 0.9f) < 0.8f);
    CHECK(weight(1.3f, 0.9f) == 0 && weight(0.2f, 0.1f) == 0);

    // Points that waver at random, more so far away: the line does not, and a bend stays a bend.
    std::mt19937 random(5);
    std::normal_distribution<float> error(0, 1);
    Surroundings w;
    w.right = edgeAt(3);
    for (RoadEdge::Point& q : w.right.points) { q.sigma = 0.05f + 0.006f * std::max(q.x, 0.0f); q.y += 0.004f * q.x * q.x + q.sigma * error(random); }
    Player r;
    r.run(0, 1, keep(w));
    const std::vector<EdgeLine::Point>& line = r.street.edge(1).line.points;
    float before = 0, after = 0, off = 0;
    for (size_t i = 1; i + 1 < line.size(); ++i) {
        const auto bent = [](float a, float b, float c) { return std::fabs(a - 2 * b + c); };
        before += bent(w.right.points[i - 1].y, w.right.points[i].y, w.right.points[i + 1].y);
        after += bent(line[i - 1].at.y, line[i].at.y, line[i + 1].at.y);
        off = std::max(off, std::fabs(line[i].at.y - 3 - 0.004f * line[i].at.x * line[i].at.x));
    }
    CHECK(line.size() == w.right.points.size() && after < 0.35f * before);
    CHECK(off < 0.35f);
    // Shown again and again it stays where it is.
    const float place = line[20].at.y;
    r.run(1, 1, keep(w));
    NEAR(line[20].at.y, place, 0.01);

    s.right = {};
    p.run(2.5, 1, keep(s));
    CHECK(p.street.edge(1).line.points.empty());
}

// ─── Marks ─────────────────────────────────────────────────────────────
void marks() {
    const float turned = 0.12f;
    const auto inside = [](float x, float y, V2 at, float length, float width) { return std::fabs(x - at.x) < 0.5f * length && std::fabs(y - at.y) < 0.5f * width; };
    std::mt19937 random(3);
    const auto g = field(turned, [&](float x, float y) {
        if (inside(x, y, {18, 0}, 3, 7)) return Surface::CROSSING;                                   // people walk to the right
        if (inside(x, y, {14, 1.5f}, 0.5f, 3)) return Surface::MARKING;                              // stop line
        if (inside(x, y, {30, 0}, 1.2f, 9) || inside(x, y, {33, 4}, 7, 1.2f)) return Surface::CROSSING;   // an angle is no crossing
        if (inside(x, y, {42, 0}, 6, 6)) return Surface::MARKING;                                    // nor is a square a line
        if (random() % 60 == 0) return Surface::CROSSING;                                            // single wrong cells
        return Surface::ROAD;
    });
    const std::vector<PaintedPlace> found = GroundField::painted(*g);
    int zebras = 0, bars = 0;
    for (const PaintedPlace& f : found) {
        (f.crossing ? zebras : bars)++;
        const float c = std::cos(turned), s = std::sin(turned), x = g->x + c * f.at.x - s * f.at.y, y = g->y + s * f.at.x + c * f.at.y;
        const float way = std::fabs(std::remainder(f.heading + turned - kRight, 3.1415927f));
        CHECK(way < 0.12f);
        if (f.crossing) {
            NEAR(x, 18, 0.4); NEAR(y, 0, 0.4); NEAR(f.half_length, 3.5, 0.6); NEAR(f.half_width, 1.5, 0.5);
        } else {
            NEAR(x, 14, 0.3); NEAR(y, 1.5, 0.3); NEAR(f.half_length, 1.5, 0.4); CHECK(f.half_width < 0.26f);
        }
    }
    CHECK(zebras == 1 && bars == 1);

    // Drawn once while many looks report it, standing on the road while we drive.
    const StreetMaker m = streetNamed("junction-green");
    Player p;
    size_t most = 0;
    float worst = 0;
    p.run(10, 1.2f, [&](double t) { return m.at(t); }, [&](const LiveState& s) {
        size_t n = 0;
        for (const ShownPaint& c : p.street.paint()) if (c.place.crossing && std::fabs(c.place.at.y) < 4) {
            ++n;
            worst = std::max(worst, std::fabs(c.place.at.x + 9.0f * static_cast<float>(s.t - 10) - 22.5f));
        }
        most = std::max(most, n);
    });
    CHECK(most == 1);
    CHECK(worst > 0 && worst < 0.5f);
}

// ─── Things ────────────────────────────────────────────────────────────
void fadesAndFlicker() {
    Player p;
    p.run(0, 0.5f, keep({}));
    float last = 0, step = 0;
    p.run(0.5, 1, keep(with({thing(ThingKind::BUILDING, 20, 6)})), [&](const LiveState&) {
        const float a = p.street.things().size() == 1 ? p.street.things()[0].alpha : 0;
        step = std::max(step, a - last);
        last = a;
    });
    CHECK(last == 1 && step < 1.05f * kPicture / kThingFade + 1e-4f);

    // Seen in every second look only: it stays, and is never drawn twice.
    float least = 1;
    size_t most = 0;
    p.run(1.5, 3, [](double t) {
        Thing o = thing(ThingKind::BUILDING, 20, 6);
        o.id = 7 + static_cast<uint32_t>(t * 5);                               // every look with a new number
        return standing(t, static_cast<int>(t * 5) % 2 ? with({}) : with({o}));
    }, [&](const LiveState&) {
        most = std::max(most, p.street.things().size());
        for (const ShownThing& o : p.street.things()) least = std::min(least, o.alpha);
    });
    CHECK(most == 1 && least > 0.6f);

    // A tree keeps its shape under another number and while it fades out.
    Thing tree = thing(ThingKind::TREE, 20, 6);
    Player t;
    t.run(0, 0.5f, keep(with({tree})));
    const float shape = t.street.things().at(0).variety;
    tree.id = 11;
    t.run(0.5, 0.5f, keep(with({tree})));
    CHECK(t.street.things().size() == 1 && t.street.things()[0].variety == shape);
    t.run(1, 0.2f, keep({}));
    CHECK(t.street.things().size() == 1 && t.street.things()[0].variety == shape);

    // Too uncertain to appear.
    Player q;
    q.run(0, 1, keep(with({thing(ThingKind::TREE, 20, 6, 0, 0.15f)})));
    CHECK(q.street.things().empty());
    Player r;
    r.run(0, 1, keep(with({thing(ThingKind::TREE, 20, 6, 0, 0.4f)})));
    CHECK(r.street.things().size() == 1 && r.street.things()[0].sure < 0.5f);
}

void thingsStandStill() {
    // Looks come five times per second and late; we drive and turn at the same time.
    const Course bend{0, 0, 0, 0.02f, 0};
    StreetMaker m(12, bend);
    m.thing(ThingKind::STREET_LAMP, 30, 4, 0.2f, 7).thing(ThingKind::BUILDING, 35, -9, 14, 9, 8);
    Player p;
    float worst = 0;
    p.run(10, 2, [&](double t) { return m.at(t); }, [&](const LiveState& s) {
        const Vec3 car = bend.at(12 * static_cast<float>(s.t - 10));
        for (const Thing& o : m.things) {
            const float c = std::cos(car.z), n = std::sin(car.z), dx = o.x - car.x, dy = o.y - car.y;
            const V2 real{c * dx + n * dy, c * dy - n * dx};
            for (const ShownThing& shown : p.street.things()) if (shown.id == o.id) worst = std::max(worst, length2(shown.pos - real));
        }
    });
    CHECK(p.street.things().size() == 2);
    CHECK(worst < 0.25f);
}

void walls() {
    // A wall of which more is seen from look to look grows; its middle moves and nothing blinks.
    Player p;
    float least = 1;
    p.run(0, 3, [](double t) {
        Thing o = thing(ThingKind::BUILDING, 0, 6);
        o.width = 6 + 4 * std::floor(static_cast<float>(t) * 5) / 5;
        o.x = 8 + 0.5f * o.width;
        return standing(t, with({o}));
    }, [&](const LiveState& s) { if (s.t > 1) least = std::min(least, p.street.things().size() == 1 ? p.street.things()[0].alpha : 0.0f); });
    CHECK(least == 1);
    CHECK(p.street.things()[0].width > 13);

    // Another wall under the same number: the old one goes and the new one comes, nothing swings around.
    Thing o = thing(ThingKind::BUILDING, 20, 6);
    Player q;
    q.run(0, 1, keep(with({o})));
    o.heading = kRight;
    bool between = false;
    q.run(1, 0.3f, keep(with({o})), [&](const LiveState&) {
        for (const ShownThing& s : q.street.things()) between = between || (std::fabs(s.heading) > 0.1f && std::fabs(s.heading - kRight) > 0.1f);
    });
    CHECK(q.street.things().size() == 2 && !between);
    q.run(1.3, 1, keep(with({o})));
    CHECK(q.street.things().size() == 1);
}

void trafficLights() {
    const auto lamps = [](LightColour c, bool ours) {
        Thing o = thing(ThingKind::TRAFFIC_LIGHT, 20, 3, 3.1f);
        o.colour = c;
        o.ours = ours;
        Player p;
        p.run(0, 1, keep(with({o})));
        return p.street.things().at(0);
    };
    const auto is = [](const ShownThing& o, float r, float y, float g) { return std::fabs(o.lit[0] - r) + std::fabs(o.lit[1] - y) + std::fabs(o.lit[2] - g) < 0.02f; };
    CHECK(is(lamps(LightColour::RED, true), 1, 0, 0));
    CHECK(is(lamps(LightColour::RED_YELLOW, true), 1, 1, 0));
    CHECK(is(lamps(LightColour::YELLOW, true), 0, 1, 0));
    CHECK(is(lamps(LightColour::GREEN, true), 0, 0, 1));
    CHECK(is(lamps(LightColour::UNKNOWN, true), 0, 0, 0));
    CHECK(is(lamps(LightColour::OFF, true), 0, 0, 0));
    CHECK(lamps(LightColour::RED, true).ours > 0.98f && lamps(LightColour::RED, false).ours == 0);
    NEAR(std::fabs(lamps(LightColour::RED, true).heading), 3.1, 0.01);           // its face looks back at us
    // Broken numbers are no colour.
    CHECK(is(lamps(static_cast<LightColour>(77), true), 0, 0, 0));

    // A change is on the display within a quarter of a second, and a lamp is out as fast when the light is lost.
    Thing o = thing(ThingKind::TRAFFIC_LIGHT, 20, 3);
    o.colour = LightColour::RED;
    Player p;
    p.run(0, 1, keep(with({o})));
    o.colour = LightColour::GREEN;
    p.run(1, 0.25f, keep(with({o})));
    CHECK(p.street.things()[0].lit[0] < 0.05f && p.street.things()[0].lit[2] > 0.95f);
    p.run(1.25, 0.25f, keep({}));
    CHECK(p.street.things().size() == 1 && p.street.things()[0].lit[2] < 0.05f);
}

// ─── Honesty ───────────────────────────────────────────────────────────
void nothingStale() {
    // The scene network stops while everything else goes on: after a few seconds nothing of it is left.
    const StreetMaker m = streetNamed("junction-green");
    const auto stopped = [&](double t) {
        LiveState s = m.at(t);
        if (t > 11) s.around = m.at(11).around;
        return s;
    };
    Player p;
    p.run(10, 3.2f, stopped);
    CHECK(!p.street.things().empty() && !p.street.ground().empty() && !p.street.edge(1).line.points.empty());
    p.run(13.2, 3.5f, stopped);
    CHECK(p.street.things().empty() && p.street.paint().empty() && p.street.ground().empty());
    CHECK(p.street.edge(0).line.points.empty() && p.street.edge(1).line.points.empty());

    // The same without any state, and at once at another moment of a trip.
    Player q;
    q.run(10, 1, [&](double t) { return m.at(t); });
    for (int i = 0; i < 180; ++i) q.show(nullptr);
    CHECK(q.street.things().empty() && q.street.ground().empty());
    Player r;
    r.run(10, 1, [&](double t) { return m.at(t); });
    const LiveState other = SceneMaker(9).at(500);
    r.show(&other);
    CHECK(r.street.things().empty() && r.street.ground().empty() && r.street.edge(1).line.points.empty());
}

void stepsBack() {
    Player calm, alert;
    const StreetMaker a = streetNamed("junction-green"), b = streetNamed("junction-alert");
    calm.run(10, 0.5f, [&](double t) { return a.at(t); });
    CHECK(calm.street.hush == 0);
    alert.run(10, 0.5f, [&](double t) { return b.at(t); });
    CHECK(alert.street.hush > 0.9f);
}

/// Everything on the display is a number and inside its limits.
bool sane(const Street& s) {
    const auto number = [](V2 v) { return std::isfinite(v.x) && std::isfinite(v.y) && length2(v) < 1000; };
    const auto part = [](float v) { return v >= 0 && v <= 1; };
    bool ok = s.things().size() <= 90 && s.paint().size() <= 40 && part(s.hush);
    for (const ShownThing& o : s.things()) {
        ok = ok && number(o.pos) && std::isfinite(o.heading) && part(o.alpha) && part(o.sure) && part(o.ours) && o.kind < ThingKind::COUNT;
        ok = ok && o.width > 0 && o.width <= 90 && o.height > 0 && o.height <= 40 && o.depth > 0 && o.bottom >= 0 && o.bottom < o.height;
        for (const float l : o.lit) ok = ok && part(l);
    }
    for (int side = 0; side < 2; ++side) for (const EdgeLine::Point& p : s.edge(side).line.points) ok = ok && number(p.at) && part(p.shown);
    for (const ShownPaint& c : s.paint()) ok = ok && number(c.place.at) && std::isfinite(c.place.heading) && c.place.half_length > 0 && part(c.alpha);
    const GroundField& g = s.ground();
    return ok && (g.empty() || (number(g.corner()) && std::isfinite(g.heading()) && g.shares().size() == 4 * static_cast<size_t>(g.rows() * g.columns())));
}

void brokenInput() {
    std::mt19937 random(11);
    const float bad[] = {NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 0, -1, 1e-30f, 3};
    const std::vector<std::string>& names = streetNames();
    std::vector<LiveState> moments;
    for (const std::string& n : names) moments.push_back(streetNamed(n).at(10));
    Player p;
    bool ok = true;
    for (int round = 0; round < 700; ++round) {
        LiveState l = moments[random() % moments.size()];
        Surroundings s = *l.around;
        l.t += round * 0.02;
        s.t += round * 0.02;
        const auto spoil = [&](float& v) { if (random() % 8 == 0) v = bad[random() % std::size(bad)]; };
        for (Thing& o : s.things) {
            for (float* v : {&o.x, &o.y, &o.heading, &o.width, &o.depth, &o.height, &o.bottom, &o.confidence}) spoil(*v);
            if (random() % 9 == 0) o.id = random() % 4;
            if (random() % 9 == 0) o.kind = static_cast<ThingKind>(random() % 12);
        }
        for (RoadArm& a : s.arms) for (float* v : {&a.x, &a.y, &a.heading, &a.width, &a.confidence}) spoil(*v);
        for (RoadEdge* e : {&s.left, &s.right}) {
            for (RoadEdge::Point& q : e->points) for (float* v : {&q.x, &q.y, &q.sigma}) spoil(*v);
            if (random() % 9 == 0) e->open.resize(random() % 9);
        }
        if (s.ground) {
            GroundMap g = *s.ground;
            for (float* v : {&g.cell, &g.x, &g.y, &g.heading}) if (random() % 20 == 0) *v = bad[random() % std::size(bad)];
            if (random() % 20 == 0) g.rows = static_cast<int>(random() % 2000) - 100;
            if (random() % 20 == 0) g.sure.resize(random() % 500);
            for (int i = 0; i < 40; ++i) g.surface[random() % g.surface.size()] = static_cast<uint8_t>(random());
            s.ground = std::make_shared<const GroundMap>(std::move(g));
        }
        if (random() % 20 == 0) s.t = static_cast<double>(bad[random() % std::size(bad)]);
        l.around = std::make_shared<const Surroundings>(std::move(s));
        p.show(random() % 30 ? &l : nullptr, random() % 10 ? 0.02f : bad[random() % std::size(bad)]);
        ok = ok && sane(p.street);
    }
    CHECK(ok);
    // It recovers completely.
    const StreetMaker m = streetNamed("junction");
    p.run(5010, 1.5f, [&](double t) { LiveState s = m.at(10); auto a = *s.around; a.t = s.t = t; s.around = std::make_shared<const Surroundings>(a); return s; });
    CHECK(p.street.things().size() == m.at(10).around->things.size());
    CHECK(p.street.ground().roadAt({15, 0}) > 0.6f);
}

} // namespace

int main() {
    borders();
    borderToTheUnknown();
    groundStandsStill();
    newLooksReplaceOldOnesGradually();
    carParks();
    belowOurCar();
    mouthsOfSideRoads();
    edges();
    marks();
    fadesAndFlicker();
    thingsStandStill();
    walls();
    trafficLights();
    nothingStale();
    stepsBack();
    brokenInput();
    return REPORT();
}
