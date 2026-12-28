/// What stands beside made-up roads: lights and their colour, lamps, signs, houses, walls, trees.
#include "check.hpp"
#include "street.hpp"
#include <map>
#include <set>

using namespace miles;
using street::Drive;
using street::Light;
using street::see;
using street::Street;

namespace {

Street road() {
    Street s;
    s.ground = [](double, double v) {
        if (v > -5.25 && v < 1.75) return Surface::ROAD;
        return v > -7.25 && v < 3.75 ? Surface::SIDEWALK : Surface::GREEN;
    };
    return s;
}

/// Things of a kind near a place of the map, only those that would be shown.
std::vector<Thing> near(const Drive& d, ThingKind kind, double u, double v, float within) {
    std::vector<Thing> out;
    double x, y;
    d.seen(u, v, x, y);
    for (const Thing& o : d.map.current()->things)
        if (o.kind == kind && o.confidence > 0.4f && std::hypot(o.x - x, o.y - y) < within) out.push_back(o);
    return out;
}

/// Error of the place for every distance, one thing per real thing, ids that stay.
void lights() {
    Street s = road();
    s.lights = {{80, 2.6, 2.4f, LightColour::RED}, {80, -1.75, 5.2f, LightColour::RED}, {80, -6, 2.4f, LightColour::RED}};
    s.masts = {{80.1, 2.6, 0, 3.4f, 0.12f, Surface::POLE}};
    Drive d(s);
    d.pitch_noise = 0.003f;
    std::set<uint32_t> ids;
    bool was_ours = false;
    while (d.car.u < 72) {
        d.go(0.1);
        const float far = static_cast<float>(80 - d.car.u);
        if (far > 45) continue;
        int count = 0;
        for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::TRAFFIC_LIGHT && o.confidence > 0.4f) ++count;
        CHECK(count <= 3);
        if (far > 30) continue;
        CHECK(count == 3);
        int ours = 0;
        for (const Light& l : s.lights) {
            const auto found = near(d, ThingKind::TRAFFIC_LIGHT, l.u, l.v, 0.6f + 0.1f * far);
            CHECK(found.size() == 1);
            if (found.empty()) continue;
            CHECK(found[0].colour == LightColour::RED);
            NEAR(found[0].bottom, l.bottom, 0.4);
            NEAR(found[0].height - found[0].bottom, 0.9, 0.05);
            ids.insert(found[0].id);
            if (found[0].ours) { ++ours; CHECK(l.v > -3); }
        }
        CHECK(ours <= 1);
        was_ours = was_ours || ours == 1;
        CHECK(near(d, ThingKind::POLE, 80.1, 2.6, 3).size() + near(d, ThingKind::STREET_LAMP, 80.1, 2.6, 3).size() <= 1);
    }
    CHECK(ids.size() == 3);
    CHECK(was_ours);
}

/// Colours: what is seen now within 0.3 s, never an old one for longer than a second.
void colours() {
    Street s = road();
    s.lights = {{40, 2.6, 2.4f, LightColour::GREEN}};
    Drive d(s);
    d.speed = 0;
    const auto colour = [&] {
        for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::TRAFFIC_LIGHT) return o.colour;
        return LightColour::OFF;
    };
    d.go(1);
    CHECK(colour() == LightColour::GREEN);
    LightColour before = LightColour::GREEN;
    for (LightColour c : {LightColour::YELLOW, LightColour::RED, LightColour::RED_YELLOW, LightColour::GREEN, LightColour::RED}) {
        s.lights[0].colour = c;
        double late = 0;
        for (; late < 2 && colour() != c; late += 0.1) { CHECK(colour() == before || late > 0.05); d.go(0.1); }
        CHECK(late < 0.31);
        d.go(1);
        CHECK(colour() == c);
        before = c;
    }
    // One look with a wrong colour is not shown, least of all a green one.
    for (LightColour wrong : {LightColour::YELLOW, LightColour::GREEN}) {
        s.lights[0].colour = wrong;
        d.go(0.1);
        CHECK(colour() == LightColour::RED);
        s.lights[0].colour = LightColour::RED;
        d.go(0.2);
    }
    // Nor are looks that are not sure of it, however many.
    s.lights[0].colour = LightColour::GREEN;
    for (int i = 0; i < 8; ++i) {
        d.step();
        SceneLook l = see(s, d.eye(), d.car);
        for (SeenLight& o : l.lights) o.colour_score = 0.6f;
        d.feed(l);
    }
    CHECK(colour() == LightColour::RED);
    s.lights[0].colour = LightColour::RED;
    d.go(0.2);
    s.lights[0].colour = LightColour::OFF;                        // LED lights look dark in single pictures
    d.go(0.2);
    CHECK(colour() == LightColour::RED);
    s.lights[0].colour = LightColour::RED;
    d.go(0.5);
    s.lights.clear();                                             // hidden by a lorry
    double shown = 0;
    while (shown < 3 && colour() == LightColour::RED) { d.step(); d.map.update(d.t, d.eye().cam, d.eye().pose, d.ego(), {}, {}, {}); shown += 0.1; }
    CHECK(shown <= 1.11);
    CHECK(colour() == LightColour::UNKNOWN);
    // A yellow that stays is none.
    s.lights = {{40, 2.6, 2.4f, LightColour::YELLOW}};
    d.go(3);
    CHECK(colour() == LightColour::YELLOW);
    d.go(4);
    CHECK(colour() == LightColour::UNKNOWN);
}

/// At night many things shine. A light must prove its colour, and what we passed or lost shows none.
void colourAtNight() {
    Street s = road();
    s.lights = {{40, 2.6, 2.4f, LightColour::GREEN}};
    Drive d(s);
    d.speed = 0;
    float sure = 0.9f;
    const auto look = [&](int times) {
        for (int i = 0; i < times; ++i) {
            d.step();
            SceneLook l = see(s, d.eye(), d.car);
            for (SeenLight& o : l.lights) {
                o.dark = true;
                if (!(sure > 0)) o.colour = LightColour::UNKNOWN;             // no signal shines in its box
                o.colour_score = sure;
            }
            d.feed(l);
        }
    };
    const auto shown = [&]() -> const Thing* {
        for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::TRAFFIC_LIGHT) return &o;
        return nullptr;
    };
    const auto is = [&](LightColour c) { return shown() && shown()->colour == c; };
    // What stays where it was put is a light. What is far larger and further away does not, but that takes a second to see.
    look(8);
    CHECK(!shown());
    look(5);
    CHECK(is(LightColour::GREEN));
    s.lights.clear();
    look(40);
    CHECK(!shown());
    s.lights = {{40, 2.6, 2.4f, LightColour::GREEN}};
    // A street lamp: something shines there, its colour is that of no signal.
    sure = 0;
    look(20);
    CHECK(!shown());
    // Yellow comes after green, red and yellow after red. From nowhere it is a lamp, too.
    sure = 0.9f;
    for (LightColour c : {LightColour::YELLOW, LightColour::RED_YELLOW}) {
        s.lights[0].colour = c;
        look(10);
        CHECK(!shown());
    }
    s.lights[0].colour = LightColour::GREEN;
    // A few looks are not enough, and those without a colour speak against it.
    look(4);
    CHECK(!shown());
    sure = 0;
    look(4);
    sure = 0.9f;
    look(4);
    CHECK(!shown());
    look(1);
    CHECK(is(LightColour::GREEN));
    // Green ends soon if the looks no longer confirm it. The light itself stays.
    sure = 0;
    look(6);
    CHECK(is(LightColour::UNKNOWN));
    sure = 0.9f;
    look(5);
    CHECK(is(LightColour::GREEN));
    s.lights[0].colour = LightColour::RED_YELLOW;
    look(10);
    CHECK(is(LightColour::UNKNOWN));
    s.lights[0].colour = LightColour::GREEN;
    look(5);
    s.lights[0].colour = LightColour::YELLOW;
    look(5);
    CHECK(is(LightColour::YELLOW));
    s.lights[0].colour = LightColour::RED;
    look(5);
    CHECK(is(LightColour::RED));
    s.lights[0].colour = LightColour::RED_YELLOW;
    look(5);
    CHECK(is(LightColour::RED_YELLOW));
    s.lights[0].colour = LightColour::RED;
    look(5);
    CHECK(is(LightColour::RED));
    // We drive on and it is hidden: five metres later nobody knows where it is.
    s.lights.clear();
    d.speed = 8;
    look(4);
    CHECK(is(LightColour::RED) && shown()->sight.height == 0);
    look(3);
    CHECK(is(LightColour::UNKNOWN));
    // A slow phone looks less often. As many looks prove as much there.
    s.lights = {{d.car.u + 40, 2.6, 2.4f, LightColour::GREEN}};
    d.speed = 0;
    d.interval = 0.45;
    look(5);
    CHECK(is(LightColour::GREEN));
}

/// The picture shows a light more exactly than its place on the road is known.
void whereTheLightIsSeen() {
    Street s = road();
    s.lights = {{60, 2.6, 2.4f, LightColour::RED}};
    Drive d(s);
    int seen = 0;
    for (int i = 0; i < 30; ++i) {
        d.step();
        SceneLook l = see(s, d.eye(), d.car);
        for (SeenLight& o : l.lights) { o.box.x0 += 6; o.box.x1 += 6; o.box.y0 -= 3; o.box.y1 -= 3; }       // the camera shook
        const std::vector<SeenLight> lights = i < 15 ? std::vector<SeenLight>{} : l.lights;
        if (i < 15) l = see(s, d.eye(), d.car);
        d.feed(l);
        if (lights.empty()) continue;
        for (const Thing& o : d.map.current()->things) {
            if (o.kind != ThingKind::TRAFFIC_LIGHT) continue;
            ++seen;
            const RoadView view{d.eye().cam, d.eye().pose, d.ego().pitch_offset};
            float u, v;
            CHECK(view.toPixel(o.x, o.y, (o.bottom + o.height) / 2, u, v));
            NEAR(u + d.eye().cam.fx * o.sight.right, (lights[0].box.x0 + lights[0].box.x1) / 2, 1.5);
            NEAR(v + d.eye().cam.fy * o.sight.down, (lights[0].box.y0 + lights[0].box.y1) / 2, 1.5);
            NEAR(o.sight.height / o.x * d.eye().cam.fy, lights[0].box.height(), 1);
        }
    }
    CHECK(seen > 10);
    s.lights.clear();
    d.go(0.4);
    for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::TRAFFIC_LIGHT) CHECK(o.sight.height == 0);
}

/// The network finds a near light a second and third time inside its housing; two lights side by side are two.
void foundTwice() {
    Street s = road();
    s.lights = {{40, 2.6, 2.4f, LightColour::RED}, {40, 3.1, 2.4f, LightColour::RED}};
    Drive d(s);
    for (int i = 0; i < 28; ++i) {
        d.step();
        SceneLook l = see(s, d.eye(), d.car);
        const std::vector<SeenLight> real = l.lights;
        for (SeenLight o : real) {
            const float w = o.box.width(), h = o.box.height();
            o.score -= 0.05f;
            o.box = {o.box.x0 + 0.2f * w, o.box.y0 + 0.2f * h, o.box.x1 - 0.2f * w, o.box.y1 - 0.2f * h};
            l.lights.push_back(o);
            o.score -= 0.05f;
            o.box.y1 -= 0.3f * h;
            l.lights.push_back(o);
        }
        d.feed(l);
        int lights = 0;
        for (const Thing& o : d.map.current()->things) lights += o.kind == ThingKind::TRAFFIC_LIGHT;
        CHECK(lights == (i > 0 ? 2 : 0));
    }
}

/// By night the network takes the rear lamps of cars for red lights: low ones never count, and on a rising road
/// the vehicle around them tells. A real light above the same vehicle stays.
void rearLamps() {
    for (const bool hill : {false, true}) {
        Street s = road();
        s.lights = {{70, 0.5, 5.0f, LightColour::RED}};
        Drive d(s);
        d.speed = 8;
        for (int i = 0; i < 25; ++i) {
            d.step();
            SceneLook l = see(s, d.eye(), d.car);
            Track car;                                            // 38 m ahead on a flat road, or 2 m higher up on a hill
            car.x = 36;
            car.box = hill ? Box{470, 224, 507, 255} : Box{470, 265, 507, 296};
            d.tracks = {car};
            SeenLight lamp;
            const float v = hill ? 246.0f : 278.0f;               // taken for a housing it seems to be 32 m away
            lamp.box = {472, v - 11, 480, v + 11};
            lamp.score = lamp.colour_score = 0.9f;
            lamp.colour = LightColour::RED;
            l.lights.push_back(lamp);
            d.feed(l);
            for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::TRAFFIC_LIGHT) {
                double x, y;
                d.seen(70, 0.5, x, y);
                CHECK(std::hypot(o.x - x, o.y - y) < 15 && o.bottom > 3);
            }
        }
        CHECK(near(d, ThingKind::TRAFFIC_LIGHT, 70, 0.5, 15).size() == 1);
    }
}

/// Weak finds only carry on what is known.
void weakLights() {
    Street s = road();
    s.lights = {{60, 2.6, 2.4f, LightColour::RED}};
    Drive d(s);
    d.speed = 8;
    const auto weak = [&](float score, int looks) {
        for (int i = 0; i < looks; ++i) {
            d.step();
            SceneLook l = see(s, d.eye(), d.car);
            for (SeenLight& o : l.lights) o.score = score;
            d.feed(l);
        }
        return near(d, ThingKind::TRAFFIC_LIGHT, 60, 2.6, 4).size();
    };
    CHECK(weak(0.45f, 35) == 0);
    CHECK(weak(0.9f, 10) == 1);
    CHECK(weak(0.45f, 8) == 1);
    CHECK(weak(0.2f, 8) == 0);
}

/// If the lights that could be ours differ, none is called ours.
void whichIsOurs() {
    Street s = road();
    s.lights = {{70, 2.4, 2.4f, LightColour::RED}, {70, 0.2, 5.2f, LightColour::GREEN}};
    Drive d(s);
    while (d.car.u < 60) {
        d.go(0.1);
        for (const Thing& o : d.map.current()->things) CHECK(!o.ours);
    }
    Street t = road();
    t.lights = {{70, -6, 2.4f, LightColour::GREEN}};              // only one for the other side
    Drive e(t);
    while (e.car.u < 60) {
        e.go(0.1);
        for (const Thing& o : e.map.current()->things) CHECK(!o.ours);
    }
}

/// Where a light stands is known to some metres only: none that we see at the junction may contradict the one that seems ours.
void whatOthersSay() {
    /// What is said about our lane. The first light may be less sure of its colour, and is hidden after some seconds.
    const auto ours = [](const std::vector<Light>& lights, float sure_of_first = 0.9f, double hidden_after = 99) {
        Street s = road();
        s.lights = lights;
        Drive d(s);
        const double end = d.t + hidden_after;
        std::set<LightColour> said;
        while (d.car.u < 45) {
            if (d.t > end && s.lights.size() == lights.size()) s.lights.erase(s.lights.begin());
            d.step();
            SceneLook l = see(s, d.eye(), d.car);
            for (SeenLight& o : l.lights) if (o.colour == lights[0].colour) o.colour_score = sure_of_first;
            d.feed(l);
            for (const Thing& o : d.map.current()->things) if (o.ours) said.insert(o.colour);
        }
        return said;
    };
    using C = LightColour;
    const std::set<C> nothing, red = {C::RED}, green = {C::GREEN};
    // Too low for one above our lane, too far left for one beside it, or behind the junction: it has a say all the same.
    CHECK(ours({{70, -0.7, 3.5f, C::GREEN}, {74, 0.3, 5.2f, C::RED}}) == nothing);
    CHECK(ours({{70, -0.7, 3.5f, C::RED}, {74, 0.3, 5.2f, C::GREEN}}) == nothing);
    CHECK(ours({{80, 2.6, 2.4f, C::GREEN}, {70, 2.4, 2.4f, C::RED}}) == nothing);
    CHECK(ours({{70, -0.7, 3.5f, C::RED}, {74, 0.3, 5.2f, C::RED}}) == red);
    // Not so the next junction, those who turn left and those far to the right.
    CHECK(ours({{90, 2.6, 2.4f, C::RED}, {60, 2.4, 2.4f, C::GREEN}}) == green);
    CHECK(ours({{70, -5, 5.2f, C::RED}, {70, 2.4, 2.4f, C::GREEN}}) == green);
    CHECK(ours({{70, 8.5, 2.4f, C::RED}, {70, 2.4, 2.4f, C::GREEN}}) == green);
    CHECK(ours({{70, -5, 5.2f, C::GREEN}, {70, 2.4, 2.4f, C::RED}}) == red);
    // A light too bright for a sure look raises a doubt as long as it is seen. A yellow one is a street lamp.
    CHECK(ours({{60, 2.6, 2.4f, C::GREEN}, {70, 0.3, 5.2f, C::RED}}, 0.5f) == nothing);
    CHECK(ours({{60, 2.6, 2.4f, C::GREEN}, {70, 0.3, 5.2f, C::RED}}, 0.5f, 2) == red);
    CHECK(ours({{60, 2.6, 2.4f, C::YELLOW}, {70, 0.3, 5.2f, C::RED}}, 0.5f) == red);
    // What the light above us showed before it left the picture says nothing about now.
    Street s = road();
    s.lights = {{28, -1, 3.5f, C::RED}, {45, 2.4, 2.4f, C::RED}};
    Drive d(s);
    while (d.car.u < 23) d.go(0.1);
    d.speed = 0;
    s.lights[1].colour = C::GREEN;
    d.go(0.8);
    bool shown = false;
    for (const Thing& o : d.map.current()->things) shown = shown || (o.ours && o.colour == C::GREEN);
    CHECK(shown);
}

void posts() {
    Street s = road();
    s.masts = {{50, 3, 0, 7.5f, 0.16f, Surface::POLE},  {50, 3, 7.5f, 7.9f, 0.7f, Surface::LAMP},
               {65, 2.9, 0, 2.2f, 0.12f, Surface::POLE}, {65, 2.9, 2.2f, 2.9f, 0.65f, Surface::SIGN},
               {58, -6.2, 0, 1.0f, 0.14f, Surface::POLE}};
    Drive d(s);
    d.pitch_noise = 0.003f;
    d.label_noise = 0.01f;
    while (d.car.u < 42) d.go(0.1);
    const auto lamp = near(d, ThingKind::STREET_LAMP, 50, 3, 1.5f), sign = near(d, ThingKind::SIGN, 65, 2.9, 3), post = near(d, ThingKind::POLE, 58, -6.2, 2);
    CHECK(lamp.size() == 1 && sign.size() == 1 && post.size() == 1);
    if (!lamp.empty()) NEAR(lamp[0].height, 7.9, 1.2);
    if (!sign.empty()) { NEAR(sign[0].height, 2.9, 0.5); NEAR(sign[0].bottom, 2.2, 0.5); NEAR(sign[0].width, 0.65, 0.35); }
    if (!post.empty()) NEAR(post[0].height, 1.0, 0.3);
    int shown = 0;
    for (const Thing& o : d.map.current()->things) if (o.confidence > 0.4f && (o.kind == ThingKind::SIGN || o.kind == ThingKind::POLE || o.kind == ThingKind::STREET_LAMP)) ++shown;
    CHECK(shown == 3);
}

/// How many posts, lamps and signs are shown.
int uprights(const Drive& d) {
    int n = 0;
    for (const Thing& o : d.map.current()->things) n += o.confidence >= 0.2f && (o.kind == ThingKind::SIGN || o.kind == ThingKind::POLE || o.kind == ThingKind::STREET_LAMP);
    return n;
}

/// A post is shown when we have driven some way and it was where it should be all the time, not before:
/// waiting in front of it proves nothing, however often it is seen.
void postsNeedAWay() {
    Street s = road();
    s.masts = {{24, 3, 0, 3, 0.14f, Surface::POLE}};
    Drive d(s);
    d.pitch_noise = 0.003f;
    d.speed = 0;
    for (int i = 0; i < 50; ++i) { d.go(0.1); CHECK(uprights(d) == 0); }
    d.speed = 10;
    while (d.car.u < 4) { d.go(0.1); CHECK(uprights(d) == 0); }
    while (d.car.u < 14) d.go(0.1);
    CHECK(near(d, ThingKind::POLE, 24, 3, 1).size() == 1);
}

/// Creeping or with few looks there is less to compare: nothing is shown before six metres and four looks.
void postsNeedSeveralLooks() {
    for (const bool creeping : {false, true}) {
        Street s = road();
        s.masts = {{creeping ? 12.0 : 30.0, 3, 0, 3, 0.14f, Surface::POLE}};
        Drive d(s);
        d.speed = creeping ? 2 : 10;
        d.interval = creeping ? 0.3 : 0.6;
        const double from = d.car.u + d.speed * d.interval;                 // the first look
        int looks = 0;
        while (d.car.u < s.masts[0].u - 5) {
            d.go(d.interval);
            ++looks;
            if (looks < 4 || d.car.u < from + 5.9) CHECK(uprights(d) == 0);
        }
        CHECK(near(d, ThingKind::POLE, s.masts[0].u, 3, 1).size() == 1);
    }
}

/// Someone who crosses the pavement may look like a post in every single picture, but is never where he should be.
void walkingPosts() {
    for (const double pace : {-1.5, 1.5}) {
        Street s = road();
        s.masts = {{35, 5 - 3 * pace, 0, 1.8f, 0.3f, Surface::POLE}};
        Drive d(s);
        d.speed = 8;
        while (d.car.u < 30) {
            s.masts[0].v += pace * d.interval;
            d.go(0.1);
            CHECK(uprights(d) == 0);
        }
    }
}

/// Lamps on wires above the lane, as in many towns: no mast stands on the road, neither before nor after we drove
/// below them, and not when a car in front hides the road there.
void hangingLamps() {
    for (bool follows : {false, true}) {
        Street s = road();
        for (double u : {40, 65, 90, 115}) for (double v : {0.3, -1.6}) s.masts.push_back({u, v, 7.2f, 7.7f, 0.7f, Surface::LAMP});
        s.masts.push_back({70, 3, 0, 7.5f, 0.16f, Surface::POLE});
        s.masts.push_back({70, 3, 7.5f, 7.9f, 0.7f, Surface::LAMP});
        if (follows) s.walls.push_back({10, -0.9, 10, 0.9, 0, 1.5f, Surface::MOVING});
        Drive d(s);
        d.pitch_noise = 0.003f;
        size_t beside = 0;
        while (d.car.u < 100) {
            d.go(0.1);
            if (follows) s.walls[0].u0 = s.walls[0].u1 = d.car.u + 10;
            for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::STREET_LAMP || o.kind == ThingKind::POLE) CHECK(o.confidence < 0.4f || o.y > 1.75f || o.y < -5.25f);
            if (d.car.u > 45 && d.car.u < 62) beside += near(d, ThingKind::STREET_LAMP, 70, 3, 2).size();
        }
        CHECK(beside >= 12);
    }
}

/// Where our road ends at another one, the sign on the far side stands straight ahead.
void behindTheEnd() {
    Street s;
    s.ground = [](double u, double v) { return u > 60 ? Surface::GREEN : (v > -5.25 && v < 1.75) || u > 53 ? Surface::ROAD : Surface::SIDEWALK; };
    s.masts = {{61.5, 0.2, 0, 1.4f, 0.12f, Surface::POLE}, {61.5, 0.2, 1.4f, 2.1f, 0.65f, Surface::SIGN}};
    Drive d(s);
    d.pitch_noise = 0.003f;
    while (d.car.u < 48) d.go(0.1);
    CHECK(near(d, ThingKind::SIGN, 61.5, 0.2, 2.5f).size() == 1);
}

/// Lights that hang above the lane with a housing larger than usual look near and low. They must not get a mast on the road.
void largeHangingLight() {
    Street s = road();
    s.lights = {{90, 0.2, 5.0f, LightColour::RED}};
    Drive d(s);
    int shown = 0;
    while (d.car.u < 75) {
        d.step();
        SceneLook l = see(s, d.eye(), d.car);
        for (SeenLight& o : l.lights) {
            const float grow = 0.35f * o.box.height();
            o.box.y0 -= grow; o.box.y1 += grow;
        }
        d.feed(l);
        for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::TRAFFIC_LIGHT && o.confidence > 0.4f) {
            CHECK(o.bottom > 4.4f);
            const float far = static_cast<float>(90 - d.car.u);
            NEAR(o.x, far, 0.25f * far);
            ++shown;
        }
    }
    CHECK(shown > 30);
}

/// Houses are walls beside the road; one long wall is one thing. This road is flat, while the map expects
/// pavements and gardens to be a little higher, so everything may stand up to a fifth nearer.
void houses() {
    Street s = road();
    s.walls = {{25, 8, 50, 8, 0, 7, Surface::BUILDING}, {58, 7, 80, 7, 0, 5, Surface::BUILDING}, {0, -9, 90, -9, 0, 1.6f, Surface::BARRIER}};
    Drive d(s);
    d.pitch_noise = 0.003f;
    d.go(3);
    int   houses = 0, walls = 0;
    float together = 0;
    for (const Thing& o : d.map.current()->things) {
        if (o.confidence < 0.4f) continue;
        if (o.kind == ThingKind::BUILDING) {
            ++houses;
            CHECK(std::fabs(std::sin(o.heading)) < 0.1f);
            CHECK(std::cos(o.heading) > 0);                       // the body lies to the right of the line
            const float real = o.x + d.car.u > 54 ? 7 : 8;
            CHECK(o.y > 0.78f * real && o.y < 1.1f * real);
            CHECK(o.height > 4 && o.height < 9 && o.width > 6 && o.depth >= 4);
        } else if (o.kind == ThingKind::BARRIER) {
            ++walls;
            CHECK(o.y < -0.78f * 9 && o.y > -1.1f * 9);
            NEAR(o.height, 1.6, 0.4);
            CHECK(std::cos(o.heading) < 0);
            together += o.width;
        }
    }
    CHECK(houses == 2);
    CHECK(walls >= 1 && walls <= 3 && together > 35);             // far away it may still be in pieces
}

/// One long front seen with many wrong labels: it falls into a few pieces, not into many.
void brokenFront() {
    Street s = road();
    s.walls = {{0, 6, 90, 6, 0, 9, Surface::BUILDING}};
    Drive d(s);
    d.pitch_noise = 0.003f;
    d.label_noise = 0.1f;
    int   pieces = 0, looks = 0;
    float together = 0;
    while (d.car.u < 60) {
        d.go(0.1);
        ++looks;
        for (const Thing& o : d.map.current()->things)
            if (o.kind == ThingKind::BUILDING && o.confidence > 0.25f) { ++pieces; together += o.width; }
    }
    CHECK(pieces < 5.5f * static_cast<float>(looks));
    CHECK(together > 11.0f * static_cast<float>(pieces));
}

/// Where road was seen no house can stand: one that seems to stand on a junction is not shown, and the body
/// of a real one ends before the street behind it.
void roadStaysFree() {
    Street s = road();
    const auto plain = s.ground;
    s.ground = [plain](double u, double v) { return (u > 40 && u < 60) || (v > 10 && v < 15) ? Surface::ROAD : plain(u, v); };
    Drive d(s);
    d.speed = 8;
    d.go(2);
    Street built = s;                                             // the houses appear when the ground is known
    built.walls = {{44, -12, 56, -12, 0, 3, Surface::BUILDING}, {22, 6, 38, 6, 0, 6, Surface::BUILDING}};
    int real = 0;
    for (int i = 0; i < 12; ++i) {
        d.step();
        d.feed(see(built, d.eye(), d.car));
        for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::BUILDING) {
            CHECK(o.y > 0);
            if (o.y < 0) continue;
            ++real;
            CHECK(o.y + o.depth < 11);
        }
    }
    CHECK(real >= 8);
}

/// A house whose foot is hidden by a hedge is shown, but never as certain.
void hiddenFoot() {
    Street s = road();
    s.walls = {{0, 5, 90, 5, 0, 1.2f, Surface::TREE}, {20, 11, 70, 11, 0, 8, Surface::BUILDING}};
    Drive d(s);
    d.go(3);
    bool shown = false;
    for (const Thing& o : d.map.current()->things) if (o.kind == ThingKind::BUILDING && o.confidence > 0.25f) {
        shown = true;
        CHECK(o.confidence < 0.5f);
        CHECK(o.y > 6 && o.y < 18);
    }
    CHECK(shown);
}

/// A narrow sign without a mast: too small to tell its distance from its size, but the network tells it.
void toldRange() {
    Street s = road();
    s.masts = {{45, -8, 1.6f, 3.4f, 0.4f, Surface::SIGN}};
    for (const bool tells : {false, true}) {
        street::Eye eye;
        eye.tells_range = tells;
        Drive d(s, eye);
        d.go(2.5);
        CHECK(near(d, ThingKind::SIGN, 45, -8, 2).size() == (tells ? 1u : 0u));
    }
}

/// Trees in a row: each at its place, none that is not there.
void trees() {
    Street s = road();
    for (double u : {20.0, 32.0, 44.0, 56.0}) {
        s.masts.push_back({u, 5.5, 0, 2, 0.35f, Surface::TREE});
        s.masts.push_back({u, 5.5, 2, 7, 3.5f, Surface::TREE});
    }
    Drive d(s);
    d.pitch_noise = 0.002f;
    while (d.car.u < 14) d.go(0.1);
    int all = 0;
    for (const Thing& o : d.map.current()->things) all += o.kind == ThingKind::TREE && o.confidence > 0.4f;
    CHECK(near(d, ThingKind::TREE, 20, 5.5, 1.5f).size() == 1);
    CHECK(near(d, ThingKind::TREE, 32, 5.5, 3.5f).size() == 1);
    CHECK(all >= 2 && all <= 5);
    const auto first = near(d, ThingKind::TREE, 32, 5.5, 3.5f);
    if (!first.empty()) { NEAR(first[0].height, 7, 2); NEAR(first[0].width, 3.5, 2); }
}

/// Standing still for a long time makes nothing more certain than it is, and nothing moves.
void waiting() {
    Street s = road();
    s.lights = {{30, 2.6, 2.4f, LightColour::RED}};
    s.masts = {{30.1, 2.6, 0, 3.4f, 0.12f, Surface::POLE}, {24, 3.2, 1.9f, 2.6f, 1.6f, Surface::SIGN}};
    Drive d(s);
    d.pitch_noise = 0.003f;
    d.go(1.2);
    d.speed = 0;
    d.go(5);
    std::map<uint32_t, Thing> before;
    for (const Thing& o : d.map.current()->things) before[o.id] = o;
    d.go(20);
    for (const Thing& o : d.map.current()->things) {
        const auto it = before.find(o.id);
        if (it == before.end() || o.confidence < 0.4f) continue;
        CHECK(std::hypot(o.x - it->second.x, o.y - it->second.y) < 1.5f);
    }
    CHECK(d.map.current()->things.size() <= 5);
}

} // namespace

int main() {
    lights();
    colours();
    colourAtNight();
    whereTheLightIsSeen();
    foundTwice();
    rearLamps();
    weakLights();
    whichIsOurs();
    whatOthersSay();
    posts();
    postsNeedAWay();
    postsNeedSeveralLooks();
    walkingPosts();
    hangingLamps();
    behindTheEnd();
    largeHangingLight();
    houses();
    brokenFront();
    roadStaysFree();
    hiddenFoot();
    toldRange();
    trees();
    waiting();
    return REPORT();
}
