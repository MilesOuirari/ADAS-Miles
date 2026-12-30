#include "check.hpp"
#include "scene.hpp"
#include "../../src/vision/sight_line.hpp"
#include <set>

using namespace miles;
using scene::Body;
using scene::Run;

namespace {

Body body(float ahead, float right, float speed) {
    Body b;
    b.ahead = ahead;
    b.right = right;
    b.speed = speed;
    return b;
}

const Track* lead(const std::vector<Track>& all, uint32_t id) {
    for (const Track& t : all) if (id && t.id == id) return &t;
    return nullptr;
}

/// Sight lines agree with RoadView where that has an answer and go on above the horizon.
void sightLines() {
    RoadView v{{1280, 960, 1000, 990, 639.5f, 479.5f}, {}, 0.01f};
    v.pose.pitch = 0.06f; v.pose.yaw = 0.04f; v.pose.roll = -0.03f; v.pose.height = 1.4f;
    const SightLines lines(v);
    for (float x : {5.0f, 20.0f, 80.0f}) for (float y : {-4.0f, 0.0f, 3.0f}) for (float z : {0.0f, 1.0f, 3.0f}) {
        float u, w, u2, w2;
        CHECK(v.toPixel(x, y, z, u, w));
        const SightLine s = lines.at(u, w);
        NEAR(s.right, y / x, 1e-4);
        NEAR(s.down, (1.4 - z) / x, 1e-4);
        lines.pixel(s, u2, w2);
        NEAR(u2, u, 0.02);
        NEAR(w2, w, 0.02);
    }
}

void following() {
    Run r(25);
    r.bodies = {body(30, 0, 0)};
    CHECK(r.tracker.tracks(r.t).empty() && r.tracker.leadId() == 0);
    r.step();
    CHECK(r.tracker.tracks(r.t).empty());                       // one sighting proves nothing
    r.run(3);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    const Track* o = lead(all, r.tracker.leadId());
    CHECK(o != nullptr);
    if (!o) return;
    NEAR(o->x, 30, 1.0);                                        // from the front bumper, not from the lens
    NEAR(o->y, 0, 0.15);
    NEAR(o->vx, 0, 0.3);
    CHECK(o->reliable && o->in_path && o->cls == ObjClass::CAR);
    CHECK(o->sigma_x > 0.3f && o->sigma_x < 3.5f);
    CHECK(o->ttc > 60);
    NEAR(o->age, 3, 0.11);
    CHECK(o->unseen < 1e-3f);
}

/// Time to contact comes from growth alone: right even if the size is unusual.
void closingIn() {
    for (float size : {0.88f, 1.0f, 1.12f}) {
        Run r(25);
        Body b = body(60, 0.1f, -8);
        b.width *= size;
        b.height *= size;
        r.bodies = {b};
        r.run(3);
        const std::vector<Track> all = r.tracker.tracks(r.t);
        const Track* o = lead(all, r.tracker.leadId());
        CHECK(o != nullptr);
        if (!o) continue;
        const float ahead = r.bodies[0].ahead;
        NEAR(ahead, 36, 0.01);
        NEAR(o->ttc, ahead / 8, 0.35);
        NEAR(o->x, ahead, 0.13 * ahead);
        NEAR(o->vx, -8, 1.2);
    }
}

/// The lead brakes hard: the closing speed must follow quickly.
void braking() {
    Run r(25);
    r.bodies = {body(35, 0, 0)};
    r.run(3);
    for (int i = 0; i < 20; ++i) { r.bodies[0].speed -= 0.6f; r.step(); }
    const std::vector<Track> all = r.tracker.tracks(r.t);
    const Track* o = lead(all, r.tracker.leadId());
    CHECK(o != nullptr);
    if (o) { NEAR(o->vx, -12, 1.8); CHECK(o->ax < -2 && o->ax > -8); }

    // We brake ourselves: known from our own sensors, no growth needed to see it.
    Run own(25);
    own.bodies = {body(35, 0, 0)};
    own.run(3);
    own.ego.accel = -4;
    own.run(1);
    const std::vector<Track> then = own.tracker.tracks(own.t);
    const Track* p = lead(then, own.tracker.leadId());
    CHECK(p != nullptr);
    if (p) NEAR(p->vx, 4, 0.8);
}

/// error / sigma over many random vehicles, calibration errors, noise and wandering boxes. In some countries and on some
/// drives everything looks larger or smaller than usual: that never averages out.
void honestSigma() {
    std::mt19937 random(7);
    std::normal_distribution<float> n(0, 1);
    int within1 = 0, within2 = 0, total = 0, small = 0;
    for (int i = 0; i < 300; ++i) {
        Run r(25);
        r.camera.random.seed(static_cast<unsigned>(i));
        r.camera.noise = 0.8f;
        r.camera.true_pitch_error = 0.0055f * n(random);
        const float scale = 0.1f * static_cast<float>(i % 3 - 1);
        r.camera.true_height_error = scale;
        Body b = body(12 + static_cast<float>(i % 50), 0, -0.5f);
        b.width *= 1 + scale + 0.06f * n(random);
        b.height *= 1 + scale + 0.08f * n(random);
        b.wander = 0.02f;
        r.bodies = {b};
        r.run(2.5f);
        const std::vector<Track> all = r.tracker.tracks(r.t);
        const Track* o = r.find(all, r.bodies[0]);
        if (!o) continue;
        const float z = std::fabs(o->x - r.bodies[0].ahead) / o->sigma_x;
        ++total;
        within1 += z < 1;
        within2 += z < 2;
        small += o->sigma_x < 0.12f * o->x + 0.5f;
    }
    CHECK(total > 285);
    const double share1 = static_cast<double>(within1) / total, share2 = static_cast<double>(within2) / total;
    CHECK(share1 > 0.55 && share1 < 0.90);                      // 0.68 if perfect
    CHECK(share2 > 0.90);                                       // 0.95 if perfect
    CHECK(small > 0.9 * total);                                 // and not honest by claiming nothing
}

/// The size learned nearby keeps the distance right when the car drives away.
void learnsSize() {
    Run r(25);
    Body b = body(9, 0, 0);
    b.width = 2.0f;                                             // a wide one
    b.height = 1.62f;
    r.bodies = {b};
    r.run(6);
    r.bodies[0].speed = 6;
    r.run(5);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    const Track* o = r.find(all, r.bodies[0]);
    CHECK(o != nullptr);
    if (o) { NEAR(o->x, 39, 2.3); NEAR(o->width, 2.0, 0.12); }  // 9 % too near if every car were average
}

void missedAndRenamed() {
    Run r(25);
    r.camera.noise = 0.7f;
    r.bodies = {body(40, 0, -1), body(33, -3.5f, 1)};
    r.run(1);
    const uint32_t id = r.tracker.leadId();
    CHECK(id != 0);
    std::set<uint32_t> ids;
    int k = 0;
    for (int i = 0; i < 80; ++i, ++k) {
        // Every third detection is missing, and every fifth calls the car a truck.
        r.step([&](size_t j, Detection& d) {
            if (static_cast<size_t>(k) % 5 == j) d.cls = ObjClass::TRUCK;
            return static_cast<size_t>(k) % 3 == j;
        });
        for (const Track& o : r.tracker.tracks(r.t)) { ids.insert(o.id); CHECK(o.cls == ObjClass::CAR); }
        CHECK(r.tracker.leadId() == id);
    }
    CHECK(ids.size() == 2);

    // Gone for half a second: still there, but marked and no longer a number to show.
    for (int i = 0; i < 5; ++i) r.step([](size_t, Detection&) { return true; });
    std::vector<Track> all = r.tracker.tracks(r.t);
    const Track* o = lead(all, id);
    CHECK(o && o->unseen > 0.45f && !o->reliable);
    for (int i = 0; i < 8; ++i) r.step([](size_t, Detection&) { return true; });
    CHECK(r.tracker.tracks(r.t).empty() && r.tracker.leadId() == 0);
}

/// One box that is far too large moves the car only a little.
void wildBox() {
    Run r(25);
    r.camera.noise = 0.5f;
    r.bodies = {body(35, 0, 0)};
    r.run(3);
    const float before = r.tracker.tracks(r.t)[0].x;
    r.step([](size_t, Detection& d) {
        const float w = 0.25f * d.box.width(), h = 0.25f * d.box.height();
        d.box = {d.box.x0 - w, d.box.y0 - h, d.box.x1 + w, d.box.y1 + h};
        return false;
    });
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    if (!all.empty()) { CHECK(all[0].unseen < 1e-3f); NEAR(all[0].x, before, 1.2); NEAR(all[0].vx, 0, 1.5); }
}

/// A box with a far too high roof starts a second track on the same car. It may not end the first.
void falseTwin() {
    Run r(0);
    r.camera.noise = 0.5f;
    r.bodies = {body(5, 0, 0)};
    r.run(2);
    const uint32_t id = r.tracker.leadId();
    CHECK(id != 0);
    for (int i = 0; i < 20; ++i) {
        r.step([i](size_t, Detection& d) {
            if (i % 5 == 0) d.box.y0 -= 0.8f * d.box.height();
            return false;
        });
        CHECK(r.tracker.leadId() == id);
    }
    CHECK(r.tracker.tracks(r.t).size() == 1);
}

/// In a jam only the roof of a car in the next lane looks out behind another one.
/// It is as high as the roof of the car ahead, but it stands elsewhere.
void roofBeside() {
    Run r(0);
    r.camera.noise = 1.0f;
    r.bodies = {body(5.3f, 0, 0), body(2.7f, -3.6f, 0), body(8, -4.4f, 0)};
    Box near_car, ahead;
    auto hidden = [&](size_t i, Detection& d) {
        if (i == 0) ahead = d.box;
        if (i == 1) near_car = d.box;
        if (i == 2) d.box = {near_car.x1 - 0.55f * ahead.width(), ahead.y0, near_car.x1 - 2, ahead.y0 + 0.6f * ahead.height()};
        return false;
    };
    for (int i = 0; i < 10; ++i) r.step(hidden);
    const uint32_t id = r.tracker.leadId();
    CHECK(id != 0);
    for (int i = 0; i < 60; ++i) {
        r.step(hidden);
        const std::vector<Track> all = r.tracker.tracks(r.t);
        const Track* o = r.find(all, r.bodies[0]);
        CHECK(o && o->id == id && r.tracker.leadId() == id);
        if (o) CHECK(std::fabs(o->box.x0 - ahead.x0) < 1);
    }
}

/// Two cars, the far one partly hidden behind the near one, change nothing about each other.
void overlapping() {
    Run r(20);
    r.camera.noise = 0.7f;
    r.bodies = {body(14, -0.6f, 0), body(24, 0.75f, 0)};
    float near_end = 0;
    auto hidden = [&](size_t i, Detection& d) {
        if (i == 0) near_end = d.box.x1;
        else d.box.x0 = near_end - 1;                           // the detector frames what is left to see
        return false;
    };
    for (int i = 0; i < 50; ++i) r.step(hidden);
    std::set<uint32_t> ids;
    for (int i = 0; i < 30; ++i) {
        r.step(hidden);
        for (const Track& o : r.tracker.tracks(r.t)) ids.insert(o.id);
    }
    CHECK(ids.size() == 2);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 2);
    if (all.size() == 2) {
        NEAR(all[0].x, 14, 1.2);
        NEAR(all[1].x, 24, 2.0);
        NEAR(all[1].y, 0.75, 0.3);
        CHECK(all[0].id == r.tracker.leadId());
    }
}

void whoLeads() {
    // Beside us, oncoming and parked at the kerb: nobody leads.
    Run r(14);
    r.bodies = {body(25, 3.6f, 0), body(90, -3.4f, -28), body(60, 3.0f, -14)};
    for (int i = 0; i < 40; ++i) { r.step(); CHECK(r.tracker.leadId() == 0); }

    // An oncoming car straight ahead (a bend starts there) does not lead either.
    Run o(20);
    o.bodies = {body(120, 0, -40)};
    for (int i = 0; i < 25; ++i) { o.step(); CHECK(i < 8 || o.tracker.leadId() == 0); }

    // Crossing from the left, seen from the side.
    Run c(5);
    Body car = body(32, -12, -5);
    car.width = 4.4f; car.length = 1.8f; car.sideways = 5; car.round = 0;
    c.bodies = {car};
    bool passed = false;
    for (int i = 0; i < 45; ++i) {
        c.step();
        CHECK(c.tracker.leadId() == 0);
        for (const Track& o : c.tracker.tracks(c.t)) passed |= o.in_path;
    }
    CHECK(passed);

    // The nearer of two in our lane; the end of a queue that never moved leads too.
    Run q(20);
    q.bodies = {body(55, 0, -20), body(63, 0.2f, -20)};
    q.run(1.2f);
    std::vector<Track> all = q.tracker.tracks(q.t);
    const Track* end = lead(all, q.tracker.leadId());
    CHECK(end != nullptr);
    if (end) NEAR(end->x, 31, 5);

    // Someone cuts in: becomes the lead within a second after entering, and stays it.
    Run in(25);
    in.bodies = {body(45, 0, 0), body(20, 3.6f, 0)};
    in.run(2);
    const uint32_t first = in.tracker.leadId();
    in.bodies[1].sideways = -1.8f;
    in.run(2);
    in.bodies[1].sideways = 0;
    in.run(0.5f);
    CHECK(first != 0 && in.tracker.leadId() != first && in.tracker.leadId() != 0);

    // A person ahead is on the path, but is never the vehicle that leads.
    Run p(10);
    Body person = body(18, 0, -5);
    person.cls = ObjClass::PERSON; person.width = 0.55f; person.height = 1.72f; person.length = 0.3f; person.round = 0;
    p.bodies = {person};
    p.run(1.5f);
    all = p.tracker.tracks(p.t);
    CHECK(all.size() == 1 && p.tracker.leadId() == 0);
    if (!all.empty()) { CHECK(all[0].in_path && all[0].cls == ObjClass::PERSON); NEAR(all[0].x, 10.5, 1.5); }
}

/// In a bend the car ahead is not straight ahead, and the one straight ahead is not in our lane.
void bends() {
    const float speed = 20, curvature = 1.0f / 250;
    for (bool lanes : {false, true}) {
        Run r(speed);
        r.ego.yaw_rate = speed * curvature;
        if (lanes) {
            r.ego.yaw_rate = 0;                                 // the lines alone must do
            for (LaneLine* l : {&r.lanes.left, &r.lanes.right}) { l->c2 = curvature / 2; l->x_end = 60; l->confidence = 1; }
            r.lanes.left.c0 = -1.75f;
            r.lanes.right.c0 = 1.75f;
            r.lanes.width = 3.5f;
            r.lanes.curvature = curvature;
            r.lanes.valid = true;
        }
        auto side = [&](float ahead) { const float x = ahead + r.camera.car.lens_to_bumper; return 0.5f * curvature * x * x; };
        r.bodies = {body(40, side(40), 0), body(30, side(30) - 3.5f, 0)};
        for (int i = 0; i < 30; ++i) {
            r.step();
            for (Body& b : r.bodies) b.right = side(b.ahead) - (&b == &r.bodies[1] ? 3.5f : 0.0f);
        }
        const std::vector<Track> all = r.tracker.tracks(r.t);
        const Track* o = lead(all, r.tracker.leadId());
        CHECK(o != nullptr);
        if (o) { NEAR(o->x, 40, 4); NEAR(o->vy, 0, 0.4); }
    }
}

/// Leaving the picture beside us: no ghosts, never the lead.
void overtaking() {
    Run r(25);
    r.bodies = {body(25, -3.5f, -6)};
    for (int i = 0; i < 60; ++i) {
        r.step();
        CHECK(r.tracker.leadId() == 0);
        for (const Track& o : r.tracker.tracks(r.t)) CHECK(o.y < -1.8f);
    }
    CHECK(r.tracker.tracks(r.t).empty());
}

/// Distances need a calibrated camera and cues that agree.
void doubtful() {
    Run r(25);
    r.camera.pose.valid = false;
    r.bodies = {body(30, 0, 0)};
    r.run(3);
    std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1 && !all[0].reliable);

    Run s(25);                                                  // calibration off by 2 degrees
    s.camera.true_pitch_error = 0.035f;
    s.bodies = {body(30, 0, 0)};
    s.run(3);
    all = s.tracker.tracks(s.t);
    CHECK(all.size() == 1 && !all[0].reliable);
    if (!all.empty()) NEAR(all[0].x, 30, 8.5);                  // the ground alone would say over 200 m

    Run n(25);                                                  // a car at the edge of sight: distance first, speed later
    n.camera.noise = 0.5f;
    n.bodies = {body(90, 0, 0)};
    n.run(1);
    all = n.tracker.tracks(n.t);
    CHECK(all.size() == 1 && !all[0].reliable && all[0].sigma_x < 0.15f * all[0].x);
    n.run(4);
    all = n.tracker.tracks(n.t);
    CHECK(all.size() == 1 && all[0].reliable);

    // Mirror image on the bonnet: far below the horizon.
    Run m(25);
    for (int i = 0; i < 20; ++i) {
        Detection d;
        d.score = 0.9f;
        d.box = {500, 700, 640, 800};
        m.t += 0.1;
        m.tracker.update(m.t, m.camera.cam, m.camera.pose, m.ego, m.lanes, {d});
    }
    CHECK(m.tracker.tracks(m.t).empty());
}

/// In dips and behind hilltops the distance is uncertain, time to contact is not.
void hills() {
    for (const float height : {-1.0f, 0.0f, 4.5f}) {            // of the wheels over the plane of our own
        Run r(25);
        r.camera.noise = 0.5f;
        r.bodies = {body(130, 0, -20)};
        while (r.bodies[0].ahead > 60) {
            r.camera.true_pitch_error = height / (r.bodies[0].ahead + r.camera.car.lens_to_bumper);
            r.step();
        }
        const std::vector<Track> all = r.tracker.tracks(r.t);
        CHECK(all.size() == 1);
        if (all.empty()) continue;
        CHECK(all[0].reliable == (height == 0));
        CHECK(all[0].ttc_reliable == (height < 1));             // nothing drives on a bridge towards us
        NEAR(all[0].ttc, 3, 0.4);
    }
}

void extrapolation() {
    Run r(25);
    r.bodies = {body(50, 0, -10)};
    r.run(3);                                                   // now 20 m
    const float now = r.tracker.tracks(r.t)[0].x, soon = r.tracker.tracks(r.t + 0.2)[0].x;
    NEAR(now - soon, 2, 0.3);
    NEAR(r.tracker.tracks(r.t + 0.2)[0].unseen, 0.2, 1e-3);
    CHECK(r.tracker.tracks(NAN).empty());
    // Sorted by distance.
    r.bodies.push_back(body(12, 3.5f, 0));
    r.run(1);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(std::is_sorted(all.begin(), all.end(), [](const Track& a, const Track& b) { return a.x < b.x; }));
}

/// Persons and cyclists are told by their height, whatever their width.
void onFootAndByBike() {
    Run r(10);
    r.camera.noise = 0.6f;
    Body walker = body(35, 5, -10), bike = body(28, 0.6f, -6);
    walker.cls = ObjClass::PERSON;
    walker.width = 0.8f; walker.height = 1.75f; walker.length = 0.4f; walker.round = 0;
    walker.sideways = -1.5f;
    bike.cls = ObjClass::BICYCLE;
    bike.width = 0.6f; bike.height = 1.75f; bike.length = 1.7f; bike.round = 0.3f;
    r.bodies = {walker, bike};
    r.run(2);                                                   // now 15 m and 16 m
    const std::vector<Track> all = r.tracker.tracks(r.t);
    const Track *w = r.find(all, r.bodies[0]), *b = r.find(all, r.bodies[1]);
    CHECK(all.size() == 2 && w && b && w != b);
    if (!w || !b) return;
    CHECK(w->cls == ObjClass::PERSON && b->cls == ObjClass::BICYCLE);
    NEAR(w->x, 15, 2);
    NEAR(w->y, 2, 0.3);
    NEAR(w->vy, -1.5, 0.5);
    NEAR(w->ttc, 1.5, 0.3);
    CHECK(!w->in_path && b->in_path);                           // still beside our way
    NEAR(b->x, 16, 2);
    NEAR(b->vx, -6, 1.2);
    CHECK(r.tracker.leadId() == b->id);                         // a cyclist ahead limits our speed
}

/// Above 70 km/h there is little time for people and cyclists: whoever is clear and near is known after half the usual time.
/// Not so a doubtful one, one still far away, one in town, or a car.
void littleTimeForPeople() {
    struct Case { ObjClass cls; float kmh, ahead, score; bool soon; };
    for (const Case c : {Case{ObjClass::PERSON, 110, 55, 0.7f, true}, Case{ObjClass::PERSON, 80, 45, 0.55f, true}, Case{ObjClass::BICYCLE, 100, 50, 0.7f, true},
                         Case{ObjClass::PERSON, 110, 55, 0.45f, false}, Case{ObjClass::PERSON, 110, 70, 0.7f, false}, Case{ObjClass::PERSON, 60, 32, 0.7f, false},
                         Case{ObjClass::CAR, 110, 55, 0.7f, false}}) {
        Run r(c.kmh / 3.6f);
        Body b = body(c.ahead, 0.3f, -c.kmh / 3.6f);
        b.cls = c.cls;
        b.score = c.score;
        if (c.cls != ObjClass::CAR) { b.width = 0.55f; b.height = 1.75f; b.length = 0.3f; b.round = 0; }
        r.bodies = {b};
        r.run(0.3f);
        std::vector<Track> all = r.tracker.tracks(r.t);
        CHECK(all.size() == 1 && !all[0].ttc_reliable);         // two or three pictures are never enough
        r.run(0.3f);
        all = r.tracker.tracks(r.t);
        CHECK(all.size() == 1 && all[0].ttc_reliable == c.soon);
        r.run(0.4f);
        all = r.tracker.tracks(r.t);
        CHECK(all.size() == 1 && all[0].ttc_reliable && all[0].in_path);
    }
}

void smallAndTall() {
    for (const float height : {1.0f, 1.3f, 1.75f, 1.95f}) {
        Run r(10);
        r.camera.noise = 0.6f;
        Body b = body(40, 0, -10);
        b.cls = ObjClass::PERSON;
        b.width = 0.3f * height; b.height = height; b.length = 0.3f; b.round = 0;
        r.bodies = {b};
        r.run(2.5f);                                            // now 15 m
        const std::vector<Track> all = r.tracker.tracks(r.t);
        CHECK(all.size() == 1 && all[0].reliable && all[0].ttc_reliable);
        if (!all.empty()) NEAR(all[0].x, 15, 2.2);
    }
}

/// Parts of a car: rear lamps in the dark, or what looks out behind another one.
void parts() {
    Run r(20);
    r.camera.noise = 0.7f;
    r.bodies = {body(30, 0, 0)};
    auto lamps = [&](size_t, Detection& d) {                    // only the middle third of the height is found
        const float h = d.box.height();
        d.box.y0 += 0.35f * h;
        d.box.y1 -= 0.27f * h;
        return false;
    };
    for (int i = 0; i < 30; ++i) r.step(lamps);
    std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    if (!all.empty()) { NEAR(all[0].x, 30, 3.5); CHECK(all[0].in_path); }   // by its height it would be 80 m

    Run half(20);
    half.camera.noise = 0.7f;
    half.bodies = {body(25, 0, 0)};
    for (int i = 0; i < 30; ++i) half.step([](size_t, Detection& d) { d.box.x1 -= 0.6f * d.box.width(); return false; });
    all = half.tracker.tracks(half.t);
    CHECK(all.size() == 1);
    if (!all.empty()) NEAR(all[0].x, 25, 3.5);                  // by its width it would be 65 m
}

/// A car that stands across the road is as wide as others are long.
void across() {
    Run r(10);
    r.camera.noise = 0.7f;
    Body b = body(50, 0, -10);
    b.width = 4.4f; b.length = 1.8f; b.round = 0;
    r.bodies = {b};
    r.run(3);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    const Track* o = lead(all, r.tracker.leadId());
    CHECK(o != nullptr);
    if (o) { NEAR(o->x, 20, 2.5); NEAR(o->ttc, 2, 0.4); CHECK(o->width > 3 && o->length < 3); }
}

/// A box that suddenly has another size frames something else: that is no movement.
void otherSize() {
    Run r(25);
    r.camera.noise = 0.5f;
    r.bodies = {body(60, 0, 0)};
    r.run(3);
    const uint32_t id = r.tracker.leadId();
    const auto larger = [](size_t, Detection& d) {              // two cars side by side in one box
        const Box b = d.box;
        d.box = {b.x0 - 0.1f * b.width(), b.y0 - 0.45f * b.height(), b.x1 + 0.5f * b.width(), b.y1};
        return false;
    };
    float before = r.tracker.tracks(r.t)[0].vx;
    r.step(larger);
    std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    if (!all.empty()) { NEAR(all[0].vx, before, 0.5); NEAR(all[0].x, 60, 7); }

    // The detector loses it and finds the car before it instead: all begins anew.
    r.run(1);
    r.bodies[0].ahead = 44;
    for (int i = 0; i < 30; ++i) {
        r.step();
        all = r.tracker.tracks(r.t);
        CHECK(all.size() == 1);
        for (const Track& o : all) CHECK(!(o.reliable || o.ttc_reliable) || o.vx > -4);
    }
    const Track* o = lead(all, r.tracker.leadId());
    CHECK(o && o->reliable);
    if (o) { NEAR(o->x, 44, 5); NEAR(o->vx, 0, 1); }
    CHECK(id != 0);
}

/// One flat box is not yet a car that stands across the road, even where a rise makes the ground seem far away.
void oneOddBox() {
    Run r(25);
    r.camera.noise = 0.3f;
    r.camera.true_pitch_error = 0.007f;
    r.bodies = {body(80, 0, 0)};
    r.run(3);
    r.step([](size_t, Detection& d) { d.box.y0 += 0.45f * d.box.height(); return false; });
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    if (!all.empty()) { CHECK(all[0].width < 2.3f); NEAR(all[0].x, 80, 9); }
}

/// The tracker says how well it knows the closing speed, also of a poor detection.
void honestSpeed() {
    for (const float score : {0.8f, 0.3f}) {
        int within1 = 0, within2 = 0, total = 0;
        double sum = 0;
        for (int i = 0; i < 200; ++i) {
            Run r(25);
            r.camera.random.seed(static_cast<unsigned>(i));
            r.camera.noise = score > 0.5f ? 0.8f : 1.5f;
            Body b = body(20 + static_cast<float>(i % 30), 0, 0);
            b.score = 0.8f;
            b.wander = score > 0.5f ? 0.02f : 0.06f;
            r.bodies = {b};
            r.run(1);
            r.bodies[0].score = score;
            r.run(3);
            const std::vector<Track> all = r.tracker.tracks(r.t);
            const Track* o = r.find(all, r.bodies[0]);
            if (!o) continue;
            ++total;
            sum += o->sigma_vx;
            within1 += std::fabs(o->vx) < o->sigma_vx;
            within2 += std::fabs(o->vx) < 2 * o->sigma_vx;
        }
        CHECK(total > 190);
        CHECK(within1 > 0.55 * total && within2 > 0.9 * total);
        CHECK(sum / total < (score > 0.5f ? 1.5 : 4.0));        // and not honest by claiming nothing
    }
}

/// If the box of a car jumps more than its score tells, the speed counts as less certain.
void restlessBoxes() {
    int within2 = 0, total = 0;
    for (unsigned seed = 0; seed < 100; ++seed) {
        Run r(25);
        r.camera.random.seed(seed);
        r.camera.noise = 0.5f;
        r.bodies = {body(45, 0, 0)};
        r.bodies[0].score = 0.6f;
        std::mt19937 random(seed);
        std::normal_distribution<float> jump(0, 0.12f);
        for (int i = 0; i < 40; ++i) {
            r.step([&](size_t, Detection& d) {
                const float dx = d.box.width() * jump(random) / 2, dy = d.box.height() * jump(random);
                d.box = {d.box.x0 - dx, d.box.y0 - dy, d.box.x1 + dx, d.box.y1};
                return false;
            });
            const std::vector<Track> all = r.tracker.tracks(r.t);
            const Track* o = i >= 20 ? r.find(all, r.bodies[0]) : nullptr;
            if (!o) continue;
            ++total;
            within2 += std::fabs(o->vx) < 2 * o->sigma_vx;
        }
    }
    CHECK(total > 1500);
    CHECK(within2 > 0.9 * total);
}

/// At night the wheels are black on black and the roof often is too: the box ends at the bumper, and below the roof.
/// While we stand behind it no wrong size may be learned from that, and when it drives off the distance must not be too long.
void darkCar() {
    float near_sum = 0, far_sum = 0;
    for (unsigned seed = 0; seed < 10; ++seed) {
        Run r(0);
        r.camera.random.seed(seed);
        r.camera.noise = 0.7f;
        r.bodies = {body(4, 0, 0)};
        const auto lamps = [](size_t, Detection& d) {
            const float metre = d.box.width() / 1.83f;
            d.dark = true;
            d.box.y0 += 0.25f * metre;
            d.box.y1 -= 0.14f * metre;
            return false;
        };
        const auto distance = [&](float truth) {
            const std::vector<Track> all = r.tracker.tracks(r.t);
            const Track* o = lead(all, r.tracker.leadId());
            CHECK(o && o->reliable);
            return o ? o->x / truth / 10 : 0;
        };
        for (int i = 0; i < 100; ++i) r.step(lamps);
        near_sum += distance(4);
        r.bodies[0].speed = 5;
        for (int i = 0; i < 40; ++i) r.step(lamps);
        far_sum += distance(24);
    }
    NEAR(near_sum, 1, 0.04);
    NEAR(far_sum, 1, 0.04);
}

/// How much speed is seen in a standing gap to a car in the dark, on average.
double speedInTheDark(float wander, float hidden, float jitter) {
    double sum = 0;
    int total = 0;
    for (unsigned seed = 0; seed < 60; ++seed) {
        Run r(25);
        r.camera.random.seed(seed);
        r.camera.noise = 0.4f;
        r.bodies = {body(30, 0, 0)};
        r.bodies[0].wander = wander;
        std::mt19937 random(seed);
        std::normal_distribution<float> n(0, 1);
        for (int i = 0; i < 40; ++i) {
            r.step([&](size_t, Detection& d) {
                const float height = d.box.height();
                d.dark = true;
                d.score = 0.45f;
                d.box.y0 += (hidden * std::clamp((17 - i) / 15.0f, 0.0f, 1.0f) + jitter * n(random)) * height;
                d.box.y1 -= 0.08f * height;
                return false;
            });
            for (const Track& o : r.tracker.tracks(r.t)) {
                if (!(o.reliable || o.ttc_reliable)) continue;
                ++total;
                sum += o.vx * o.vx;
            }
        }
    }
    CHECK(total > 1500);
    return std::sqrt(sum / std::max(1, total));
}

/// The sides of a car are hard to see in the dark. And of its height first only the band with the lamps is seen, then more
/// and more up to the roof, or now this and now that. None of it is a movement.
void darkMovement() {
    CHECK(speedInTheDark(0.04f, 0, 0) < 0.78);
    CHECK(speedInTheDark(0, 0.2f, 0) < 0.35);
    CHECK(speedInTheDark(0, 0, 0.1f) < 0.24);
}

/// The lens hangs higher than the calibration says. While we stand behind a car of usual size, its width speaks against that.
void wrongHeight() {
    Run r(0);
    r.camera.noise = 0.5f;
    r.camera.true_height_error = 0.08f;
    r.bodies = {body(5, 0, 0)};
    r.run(15);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    if (!all.empty()) NEAR(all[0].x, 5, 0.3);
}

/// The detector guesses the hidden end of a car behind another one, once more, once less. That is no movement.
void guessedEnd() {
    float sum = 0;
    for (unsigned seed = 0; seed < 40; ++seed) {
        Run r(20);
        r.camera.random.seed(seed);
        r.camera.noise = 0.7f;
        r.bodies = {body(12, -1.3f, 0), body(28, -0.6f, 0)};
        r.bodies[1].wander = 0.03f;
        for (int i = 0; i < 60; ++i) {
            r.step();
            const std::vector<Track> all = r.tracker.tracks(r.t);
            const Track* o = i < 30 ? nullptr : r.find(all, r.bodies[1]);
            if (o) sum += o->vx / (40 * 30);
        }
    }
    CHECK(sum > -0.35f);
}

/// We come closer to a car behind another one, and some boxes frame both. That is no harder braking.
void oneBoxForTwo() {
    float worst = 0;
    int known = 0;
    for (unsigned seed = 0; seed < 20; ++seed) {
        Run r(25);
        r.camera.random.seed(seed);
        r.camera.noise = 0.4f;
        r.bodies = {body(22, 0.8f, 0), body(62, -0.9f, -7)};
        for (int i = 0; i < 40; ++i) {
            r.step([i](size_t which, Detection& d) {
                const float wide = d.box.width(), tall = d.box.height();
                if (which == 1 && i > 20 && i % 4 < 2) d.box = {d.box.x0, d.box.y0 - 0.1f * tall, d.box.x1 + 0.4f * wide, d.box.y1 + 0.15f * tall};
                return false;
            });
            for (const Track& o : r.tracker.tracks(r.t)) {
                if (o.y > 0 || !(o.reliable || o.ttc_reliable) || i < 20) continue;
                ++known;
                worst = std::min(worst, o.vx);
            }
        }
    }
    CHECK(known > 100);
    CHECK(worst > -11);
}

/// We come closer to a car. From one picture to the next its box takes in something beside it, and above it, and stays like that,
/// but the wheels do not move down. The car is as far away as before.
void sideJump() {
    for (const float higher : {0.0f, 0.3f}) {
        float worst = 0;
        for (unsigned seed = 0; seed < 20; ++seed) {
            Run r(25);
            r.camera.random.seed(seed);
            r.camera.noise = 0.4f;
            r.bodies = {body(48, 0, -7)};
            r.run(2);
            for (int i = 0; i < 14; ++i) {
                r.step([&](size_t, Detection& d) {
                    d.box.x1 += 0.3f * d.box.width();
                    d.box.y0 -= higher * d.box.height();
                    return false;
                });
                for (const Track& o : r.tracker.tracks(r.t)) if (o.reliable || o.ttc_reliable) worst = std::min(worst, o.vx);
            }
            for (const Track& o : r.tracker.tracks(r.t)) NEAR(o.width, 1.3 * 1.83, 0.2);        // what stays is its size from now on
        }
        CHECK(worst > -9.5f);
    }
}

/// A box that slowly takes in more than the car grows in width alone; height and lower edge stay where they are.
/// Only what several of them show is a change of speed.
void onlyWider() {
    float worst = 0;
    for (unsigned seed = 0; seed < 20; ++seed) {
        Run r(25);
        r.camera.random.seed(seed);
        r.camera.noise = 0.4f;
        r.bodies = {body(28, 0, 0)};
        r.run(3);
        for (int i = 0; i < 12; ++i) {
            r.step([i](size_t, Detection& d) {
                const float more = 0.02f * static_cast<float>(i + 1) * d.box.width();
                d.box.x0 -= more / 2;
                d.box.x1 += more / 2;
                return false;
            });
            for (const Track& o : r.tracker.tracks(r.t)) if (o.reliable || o.ttc_reliable) worst = std::min(worst, o.vx);
        }
    }
    CHECK(worst > -4.4f);
}

/// Wet road or a reflection right before the bonnet is no car. A flat sports car that came closer is one.
void lowShapes() {
    for (const float height : {1.0f, 1.15f, 1.35f}) {
        Run r(15);
        r.camera.noise = 0.5f;
        Body b = body(3, 0, 0);
        b.height = height;
        b.length = 2;
        r.bodies = {b};
        r.run(1);
        CHECK(r.tracker.tracks(r.t).empty() == (height < 1.2f));
    }
    Run r(10);
    r.camera.noise = 0.5f;
    Body flat = body(15, 0, -4);
    flat.height = 1.17f;
    r.bodies = {flat};
    r.run(1);
    const uint32_t id = r.tracker.leadId();
    r.run(2);
    r.bodies[0].speed = 0;
    r.run(2);                                                   // now 3 m
    CHECK(id != 0 && r.tracker.leadId() == id);
}

/// White paint on a wet road at night: the detector sees a car there, but never a clear one, and its upper edge
/// is the far end of the paint. A dark car has no better score, a flat one is no taller: both are cars.
void paintedRoad() {
    const auto thing = [](float ahead, float height, float score) {
        Body b = body(ahead, 0, -12);
        b.height = height;
        b.score = score;
        return b;
    };
    Run r(12);
    r.camera.noise = 1;
    Body paint = thing(19, 0.01f, 0.45f);
    paint.length = 75;
    paint.width = 2.2f;
    r.bodies = {paint};
    while (r.bodies[0].ahead > 1) {
        r.step();
        CHECK(r.tracker.tracks(r.t).empty() && r.tracker.leadId() == 0);
    }
    // The second one is like a real car behind which we stopped: at first its boxes were low and its score 0.53.
    for (const Body& real : {thing(19, 1.43f, 0.45f), thing(19, 1.17f, 0.53f)}) {
        Run q(12);
        q.camera.noise = 1;
        q.bodies = {real};
        q.run(0.3f);                                            // no later than any other
        CHECK(q.tracker.tracks(q.t).size() == 1 && q.tracker.leadId() != 0);
        q.bodies[0].score = 0.3f;                               // and it stays one
        for (int i = 0; i < 10; ++i) { q.step(); CHECK(q.tracker.leadId() != 0); }
    }
    // Without a known camera position nobody knows how tall anything is.
    Run u(12);
    u.camera.pose.valid = false;
    u.bodies = {paint};
    u.run(1);
    CHECK(u.tracker.tracks(u.t).size() == 1);
    // The analysed part of the picture ends in the middle of a dark car: what is left looks flat.
    Run h(12);
    h.bodies = {thing(12, 1.43f, 0.45f)};
    for (int i = 0; i < 6; ++i) h.step([](size_t, Detection& d) {
        d.box.y0 += 0.5f * d.box.height();
        d.truncated = true;
        return false;
    });
    CHECK(h.tracker.tracks(h.t).size() == 1);
}

/// Broken input must not poison the state.
void nonsense() {
    Run r(25);
    r.bodies = {body(30, 0, 0)};
    r.run(2);
    const uint32_t id = r.tracker.leadId();
    Detection bad;
    bad.score = 0.9f;
    bad.box = {NAN, 400, 700, 500};
    Detection thin = bad, wild = bad;
    thin.box = {600, 400, 600, 500};
    wild.box = {-1e30f, -1e30f, 1e30f, 1e30f};
    Detection odd = bad, vague = bad;
    odd.box = vague.box = {600, 400, 700, 500};
    odd.cls = ObjClass::COUNT;
    vague.score = NAN;
    EgoMotion lost;                                             // speed unknown, everything else not a number
    lost.accel = lost.yaw_rate = lost.pitch_offset = NAN;
    r.t += 0.1;
    r.tracker.update(r.t, r.camera.cam, r.camera.pose, lost, r.lanes, {bad, thin, wild, odd, vague});
    CameraPose broken = r.camera.pose;
    broken.pitch = broken.height = NAN;
    r.tracker.update(r.t + 0.005, r.camera.cam, broken, r.ego, r.lanes, {wild});
    r.tracker.update(NAN, r.camera.cam, r.camera.pose, r.ego, r.lanes, {});
    r.tracker.update(r.t + 0.01, Intrinsics{}, r.camera.pose, r.ego, r.lanes, {});
    r.run(1);
    CHECK(r.tracker.leadId() == id);
    std::vector<Track> all = r.tracker.tracks(r.t);
    for (const Track& o : all) CHECK(std::isfinite(o.x) && std::isfinite(o.vx) && std::isfinite(o.y) && std::isfinite(o.sigma_x));
    NEAR(all.empty() ? 0 : all[0].x, 30, 3);

    // The clock jumps back or the camera pauses: start again instead of guessing.
    r.t -= 50;
    r.step();
    CHECK(r.tracker.leadId() == 0);
    r.run(1);
    CHECK(r.tracker.leadId() != 0);
    r.step([](size_t, Detection&) { return false; }, 5.0f);
    CHECK(r.tracker.leadId() == 0);
    r.tracker.reset();
    CHECK(r.tracker.tracks(r.t).empty());
}

/// Without any own speed the picture alone must do.
void unknownSpeed() {
    Run r(0);
    r.ego = EgoMotion{};
    r.bodies = {body(30, 0, -3)};
    r.run(3);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    if (!all.empty()) { NEAR(all[0].x, 21, 2); NEAR(all[0].ttc, 7, 1.0); CHECK(all[0].in_path); }
}

/// Lens position and offset belong to the car, not to the road user.
void ownShape() {
    Run r(20);
    r.camera.car.lens_to_bumper = 2.4f;
    r.camera.car.lens_offset = 0.4f;
    r.tracker.setOwnCar(r.camera.car);
    r.bodies = {body(15, 0.5f, 0)};
    r.run(3);
    const std::vector<Track> all = r.tracker.tracks(r.t);
    CHECK(all.size() == 1);
    if (!all.empty()) { NEAR(all[0].x, 15, 0.8); NEAR(all[0].y, 0.5, 0.12); }
}

} // namespace

int main() {
    sightLines();
    following();
    closingIn();
    braking();
    honestSigma();
    learnsSize();
    missedAndRenamed();
    wildBox();
    falseTwin();
    roofBeside();
    overlapping();
    whoLeads();
    bends();
    overtaking();
    doubtful();
    hills();
    onFootAndByBike();
    littleTimeForPeople();
    smallAndTall();
    parts();
    across();
    otherSize();
    oneOddBox();
    honestSpeed();
    restlessBoxes();
    darkCar();
    darkMovement();
    wrongHeight();
    guessedEnd();
    oneBoxForTwo();
    sideJump();
    onlyWider();
    lowShapes();
    paintedRoad();
    extrapolation();
    nonsense();
    unknownSpeed();
    ownShape();
    return REPORT();
}
