/// Calm motion between noisy measurements: fades, new numbers, jumps, directions, lamps and broken input.
#include "../../src/view/scene.hpp"
#include "../../tools/view/scenes.hpp"
#include "check.hpp"
#include <algorithm>
#include <random>

using namespace miles;
using namespace miles::view;

namespace {

constexpr float kPicture = 1.0f / 60;

/// Shows a state for a while; its time and the measured positions go on.
struct Player {
    Scene  scene;
    double t = 100;
    template <class Each>
    void run(LiveState s, float seconds, Each each) {
        const int n = static_cast<int>(seconds / kPicture + 0.5f);
        for (int i = 0; i < n; ++i) {
            t += static_cast<double>(kPicture);
            s.t = t;
            for (Track& o : s.tracks) { o.x += o.vx * kPicture; o.y += o.vy * kPicture; }
            scene.update(&s, kPicture);
            each();
        }
    }
    void run(const LiveState& s, float seconds) { run(s, seconds, [] {}); }
    const Actor& only() const { static const Actor none; return scene.actors().size() == 1 ? scene.actors()[0] : none; }
};

SceneMaker road(float speed) { return SceneMaker(speed).lanes(3.5f).outer(true, true); }
constexpr ObjClass CAR = ObjClass::CAR, PERSON = ObjClass::PERSON;

void fades() {
    Player p;
    p.run(road(20).at(0), 1);
    CHECK(p.scene.actors().empty());
    p.run(road(20).add(CAR, 30, 0).at(0), 0.15f);
    NEAR(p.only().alpha, 0.5, 0.08);
    p.run(road(20).add(CAR, 30, 0).at(0), 0.2f);
    CHECK(p.only().alpha == 1);
    p.run(road(20).at(0), 0.15f);
    NEAR(p.only().alpha, 0.5, 0.08);
    p.run(road(20).at(0), 0.2f);
    CHECK(p.scene.actors().empty());
}

void smoothBetweenMeasurements() {
    // 12 measurements per second with 0.25 m noise, a car coming closer at 8 m/s.
    std::mt19937 random(1);
    std::normal_distribution<float> noise(0, 0.25f);
    Player p;
    LiveState s = road(25).add(CAR, 70, 0, -8).at(0);
    float real = 70, last = 0, worst_step = 0, worst_error = 0;
    for (int i = 0; i < 360; ++i) {
        real -= 8 * kPicture;
        if (i % 5 == 0) s.tracks[0].x = real + noise(random); else s.tracks[0].x -= 8 * kPicture;
        s.t = 50 + i * static_cast<double>(kPicture);
        p.scene.update(&s, kPicture);
        const float at = p.only().pos.x;
        if (i > 60) {
            worst_step  = std::max(worst_step, std::fabs(at - last + 8 * kPicture));
            worst_error = std::max(worst_error, std::fabs(at - 0.5f * p.only().length - kLensToBumper - real));
        }
        last = at;
    }
    CHECK(worst_step < 0.08f);                 // a third of the noise from one picture to the next
    CHECK(worst_error < 0.6f);
}

void newNumbers() {
    // The same car under a new number goes on without a blink.
    Player p;
    LiveState s = road(20).add(CAR, 30, 0).at(0);
    p.run(s, 1);
    s.tracks[0].id = 9;
    s.tracks[0].x = 30.8f;
    bool steady = true;
    p.run(s, 0.5f, [&] { steady = steady && p.scene.actors().size() == 1 && p.only().alpha == 1; });
    CHECK(steady && p.only().id == 9);

    // Another car in another lane: nobody slides across the lanes, whether the number is new or used again.
    for (const uint32_t id : {1u, 2u}) {
        Player q;
        LiveState a = road(20).add(CAR, 30, -3.5f).at(0);
        q.run(a, 1);
        a.tracks[0].y = 3.5f;
        a.tracks[0].id = id;
        bool between = false;
        q.run(a, 1, [&] { for (const Actor& o : q.scene.actors()) between = between || std::fabs(o.pos.y) < 2.8f; });
        CHECK(!between);
        NEAR(q.only().pos.y, 3.5, 0.05);
    }

    // A real lane change is slow and stays one car.
    Player c;
    LiveState b = road(20).add(CAR, 30, -3.5f, 0, 1.2f).at(0);
    size_t most = 0;
    c.run(b, 2.8f, [&] { most = std::max(most, c.scene.actors().size()); });
    CHECK(most == 1);
    NEAR(c.only().pos.y, -0.15, 0.4);
    CHECK(c.only().heading > 0.01f && c.only().heading < 0.2f);
}

void changedClass() {
    Player p;
    LiveState s = road(20).add(CAR, 30, 0).at(0);
    p.run(s, 1);
    s.tracks[0].cls = ObjClass::TRUCK;
    s.tracks[0].length = 10; s.tracks[0].height = 3.6f;
    p.run(s, 0.2f);
    CHECK(p.only().id == 1 && p.only().model == ModelId::CAR && p.only().height < 1.6f);       // a short mistake of the detector
    p.run(s, 1.2f);
    CHECK(p.only().model == ModelId::TRUCK && p.only().alpha == 1);
}

/// Nobody has seen its front: it is drawn without one, and as it stands if at least that is known.
void withoutFront() {
    constexpr float quarter = 1.5708f;
    const auto stands = [](float heading, float vx = 0, float speed = 0) {
        LiveState s = road(speed).add(CAR, 15, -6, vx).faceless(true).at(0);
        s.tracks[0].heading = heading;
        return s;
    };
    Player p;
    p.run(stands(0.4f), 2);
    CHECK(p.only().front == 0 && p.only().alpha == 1);
    NEAR(p.only().heading, 0.4, 0.02);
    CHECK(p.only().length > 4);
    // The other end is the same answer: nothing turns, nothing blinks.
    float worst = 0, least = 1;
    for (int look = 0; look < 12; ++look) p.run(stands(look % 2 ? 0.4f : 0.4f - 2 * quarter), 0.2f, [&] {
        worst = std::max(worst, std::fabs(std::remainder(p.only().heading - 0.4f, 2 * quarter)));
        least = std::min(least, p.only().alpha);
    });
    CHECK(worst < 0.02f && least == 1 && p.only().front == 0);

    // Nothing is known: no direction is made up, not from the road and not from a speed that the tracker did not believe either.
    for (const float vx : {0.0f, 14.0f, -14.0f}) {
        Player q;
        LiveState s = stands(1.0f, vx, 14);
        s.tracks[0].x = 40;
        s.tracks[0].heading_sigma = kInf;
        q.run(s, 0.5f);
        CHECK(q.only().front == 0);
        NEAR(q.only().length, q.only().width, 0.02);           // as deep as wide: it does not lie along or across the road
        NEAR(q.only().heading, std::atan2(-6.0f, 41.7f), 0.12);
        CHECK(q.only().brake == 0);
    }

    // The movement tells: the front fades in, first of all on the right side. Later doubt takes it away again.
    LiveState s = stands(0.2f);
    Player r;
    r.run(s, 1);
    s.tracks[0].heading = 0.2f - 2 * quarter; s.tracks[0].heading_sigma = 0.1f;
    bool wrong = false, half = false;
    r.run(s, 1, [&] {
        wrong = wrong || (r.only().front > 0 && std::cos(r.only().heading - s.tracks[0].heading) < 0.9f);
        half = half || (r.only().front > 0.2f && r.only().front < 0.8f);
    });
    CHECK(r.only().front == 1 && !wrong && half && r.scene.actors().size() == 1);
    s.tracks[0].heading_sigma = quarter;
    r.run(s, 1);
    CHECK(r.only().front == 0);
    NEAR(r.only().heading, 0.2 - 2 * quarter, 0.02);

    // Not even in its first moment, and one whose front is known has it at once.
    for (const bool known : {false, true}) {
        LiveState n = stands(0.4f);
        if (known) n.tracks[0].heading_sigma = 0.1f;
        Player q;
        bool right = true;
        q.run(n, 0.2f, [&] { right = right && q.only().front == (known ? 1.0f : 0.0f); });
        CHECK(right);
    }
    // The nearest point was measured and the body lies behind it, the same body for both answers.
    for (const float heading : {0.4f, 0.4f - 2 * quarter}) {
        LiveState n = stands(heading);
        n.tracks[0].body = {};
        Player q;
        q.run(n, 1);
        NEAR(q.only().pos.y, -6 + 0.5f * q.only().length * std::sin(0.4f) * std::cos(0.4f), 0.05);
    }

    // Rear lamps need a rear.
    LiveState close = road(20).add(CAR, 30, 0, -9).lead().at(0);
    Player b;
    b.run(close, 0.8f);
    CHECK(b.only().brake > 0.9f);
    close.tracks[0].heading_sigma = quarter;
    Player c;
    c.run(close, 0.8f);
    CHECK(c.only().brake == 0 && c.only().lead > 0.9f);
}

/// The measured heading of a road user, with small errors, dropouts and turns.
void measuredHeadings() {
    const auto facing = [](ObjClass cls, float heading, float sigma, float vx = 0, float vy = 0, float speed = 0) {
        LiveState s = road(speed).add(cls, 15, -6, vx, vy).at(0);
        s.tracks[0].heading = heading;
        s.tracks[0].heading_sigma = sigma;
        return s;
    };
    const auto shown = [](const LiveState& s, float seconds = 2) {
        Player p;
        p.run(s, seconds);
        return static_cast<double>(p.only().heading);
    };
    // Standing across the road, and people who stand still: only the camera knows.
    NEAR(shown(facing(CAR, 1.4f, 0.2f)), 1.4, 0.02);
    NEAR(shown(facing(PERSON, -2.3f, 0.3f)), -2.3, 0.02);
    // Damaged: as if it were not known.
    Player broken;
    broken.run(facing(CAR, NAN, 0.2f), 1);
    CHECK(broken.only().front == 0 && std::isfinite(broken.only().heading));

    // From -170 to 170 degrees the short way round, and without a jump.
    Player p;
    p.run(facing(PERSON, -2.97f, 0.2f), 1);
    float last = p.only().heading, step = 0;
    bool wrong_way = false;
    p.run(facing(PERSON, 2.97f, 0.2f), 1.5f, [&] {
        const float now = p.only().heading;
        step = std::max(step, std::fabs(std::remainder(now - last, 6.2831853f)));
        wrong_way = wrong_way || std::fabs(now) < 2.9f;
        last = now;
    });
    CHECK(!wrong_way && step < 0.05f);
    NEAR(last, 2.97, 0.02);

    // Front and back mixed up in one look of five: the car does not turn round for that.
    Player q;
    q.run(facing(CAR, 0.1f, 0.2f), 1);
    float worst = 0;
    for (int look = 0; look < 15; ++look) q.run(facing(CAR, look % 5 == 4 ? 0.1f + 3.1416f : 0.1f, 0.2f), 0.1f, [&] { worst = std::max(worst, std::fabs(q.only().heading - 0.1f)); });
    CHECK(worst < 0.05f);
    // When it lasts, the picture changes over; no car spins on the spot.
    bool between = false;
    q.run(facing(CAR, 0.1f + 3.1416f - 6.2832f, 0.2f), 2, [&] {
        for (const Actor& a : q.scene.actors()) between = between || (std::fabs(a.heading) > 0.3f && std::fabs(a.heading) < 2.8f);
    });
    CHECK(!between);
    NEAR(q.only().heading, -3.04, 0.03);

    // We turn on the spot of a junction while the other one stands: it keeps its direction on the road in every picture.
    Player r;
    LiveState turning = facing(CAR, 0.8f, 0.2f, 0, 0, 5);
    turning.ego.yaw_rate = 0.5f;
    float real = 0.8f, off = 0;
    int n = 0;
    r.run(turning, 0.1f);
    for (int k = 0; k < 90; ++k) {
        real -= 0.5f * kPicture;
        if (++n % 6 == 0) turning.tracks[0].heading = real;
        r.run(turning, kPicture);
        if (k > 30) off = std::max(off, std::fabs(r.only().heading - real));
    }
    CHECK(off < 0.06f);

    // Backwards out of a parking space: it faces where it faces, and its wheels turn backwards.
    Player b;
    b.run(facing(CAR, 0, 0.2f, -2, 0), 1.5f);
    NEAR(b.only().heading, 0, 0.05);
    CHECK(b.only().speed < -1);
    const float before = b.only().travelled;
    b.run(facing(CAR, 0, 0.2f, -2, 0), 0.5f);
    CHECK(b.only().travelled < before);
}

void certainty() {
    Player p;
    LiveState s = road(20).add(CAR, 30, 0, 0, 0, false).at(0);
    p.run(s, 1);
    CHECK(p.only().certainty < 0.05f);
    s.tracks[0].reliable = true;
    p.run(s, 1);
    CHECK(p.only().certainty > 0.95f);
    s.tracks[0].reliable = false;
    s.alert.kind = AlertKind::CLOSING_IN;
    s.alert.level = AlertLevel::CRITICAL;
    s.alert.track = s.tracks[0].id;
    p.run(s, 1);
    CHECK(p.only().certainty > 0.95f);                                     // the driver is warned about it
}

void lamps() {
    const auto brake = [](const LiveState& s) { Player p; p.run(s, 0.8f); return p.only().brake; };
    CHECK(brake(road(20).add(CAR, 30, 0).lead().at(0)) < 0.05f);
    CHECK(brake(road(20).add(CAR, 30, 0, -9).lead().at(0)) > 0.9f);
    CHECK(brake(road(20).add(CAR, 60, -3.5f, -45).at(0)) < 0.05f);         // oncoming traffic shows no rear lamps
    LiveState slows = road(20).add(CAR, 30, 0).at(0);
    slows.tracks[0].ax = -4;
    CHECK(brake(slows) > 0.9f);
    slows.tracks[0].reliable = false;
    CHECK(brake(slows) < 0.05f);                                           // not known well enough to say so

    Player own;
    own.run(road(20).braking(-3).at(0), 0.6f);
    CHECK(own.scene.brake > 0.95f);
    own.run(road(20).braking(0.2f).at(0), 0.8f);
    CHECK(own.scene.brake < 0.05f);
}

void alertsAndPath() {
    Player p;
    p.run(sceneNamed("caution").at(0), 0.4f);
    CHECK(p.scene.alert[1] > 0.95f && p.scene.alert[2] < 0.05f);
    p.run(sceneNamed("critical").at(0), 0.4f);
    CHECK(p.scene.alert[2] > 0.95f && p.scene.alert[1] < 0.3f);
    p.run(road(20).at(0), 1.5f);
    for (const float a : p.scene.alert) CHECK(a < 0.05f);
    CHECK(p.scene.path_alpha == 1 && p.scene.path_length > 45);            // free road: reaches far

    Player q;
    q.run(road(20).add(CAR, 18, 0).lead().at(0), 2);
    NEAR(q.scene.path_length, 17.6, 0.2);                                  // ends just before the car ahead
    q.run(road(9).add(PERSON, 11, 0.4f).alert(AlertKind::PERSON_AHEAD, AlertLevel::CRITICAL).at(0), 2);
    NEAR(q.scene.path_length, 10.6, 0.2);                                  // or before the person of the alert
    q.run(road(0).at(0), 2);
    CHECK(q.scene.path_alpha == 0);                                        // standing: no path

    // The path follows the lane in a bend.
    Player b;
    b.run(SceneMaker(20).lanes(3.5f, 0.006f).at(0), 2);
    NEAR(b.scene.pathAt(40), 0.003 * 1600, 0.25);
}

void lines() {
    Player p;
    p.run(road(25).at(0), 1);
    CHECK(p.scene.lines().size() == 4);
    CHECK(p.scene.road_alpha == 1);

    // While changing lanes the names of the lines change, the lines do not.
    bool all_there = true;
    for (int i = 0; i < 120; ++i) {
        const float offset = 3.5f * static_cast<float>(i) / 120;           // to the right
        const bool over = offset > 1.75f;
        const LiveState s = SceneMaker(25).lanes(3.5f, 0, 70, false, over, over ? offset - 3.5f : offset).outer(true, !over).at(0);
        p.run(s, kPicture);
        int visible = 0;
        for (const ShownLine& l : p.scene.lines()) visible += l.alpha > 0.7f && l.line.c0 > -5.6f - offset && l.line.c0 < 5.6f - offset;
        all_there = all_there && visible >= 3;
    }
    CHECK(all_there);

    p.run(SceneMaker(25).at(0), 0.15f);
    CHECK(!p.scene.lines().empty() && p.scene.lines()[0].alpha < 0.7f);
    p.run(SceneMaker(25).at(0), 0.5f);
    CHECK(p.scene.lines().empty() && p.scene.road_alpha == 0);

    LiveState weak = road(25).at(0);
    weak.lanes.left.confidence = 0.2f;
    Player w;
    w.run(weak, 1);
    float left = 1, right = 0;
    for (const ShownLine& l : w.scene.lines()) if (l.own > 0.5f) (l.line.c0 < 0 ? left : right) = l.alpha;
    CHECK(left < 0.5f && right == 1);
}

void ownMovement() {
    Player p;
    p.run(SceneMaker(10).at(0), 1);
    const double begin = p.scene.travelled;
    p.run(SceneMaker(10).at(0), 2);
    NEAR(p.scene.travelled - begin, 20, 0.05);
    LiveState unknown = SceneMaker(10).at(0);
    unknown.ego.speed_sigma = kInf;                                        // the ground stands still rather than guess
    p.run(unknown, 2);
    const double stop = p.scene.travelled;
    p.run(unknown, 1);
    NEAR(p.scene.travelled, stop, 0.01);
}

void jumpInTime() {
    // A tap on the time line of a replay: the new moment is there at once.
    Player p;
    p.run(road(20).add(CAR, 30, 0).at(0), 1);
    p.t += 300;
    p.run(SceneMaker(5).lanes(3).add(CAR, 12, 3).at(0), kPicture);
    CHECK(p.scene.actors().size() == 1 && p.only().alpha == 1);
    NEAR(p.only().pos.y, 3, 0.01);
    NEAR(p.scene.speed, 5, 0.01);
}

/// A measured solid box gives the size and the place of the middle, together with the direction it was measured for.
void measuredBodies() {
    const auto boxed = [](float heading, float sigma, Track::Body body) {
        LiveState s = road(0).add(CAR, 15, -6).at(0);
        s.tracks[0].heading = heading;
        s.tracks[0].heading_sigma = sigma;
        s.tracks[0].body = body;
        return s;
    };
    const auto shown = [](const LiveState& s) { Player p; p.run(s, 4); return p.only(); };
    const Track::Body body{1.3f, 0.6f, 5.0f, 1.95f, 1.75f};
    const Actor a = shown(boxed(1.2f, 0.2f, body));
    NEAR(a.pos.x, 1.7 + 15 + 1.3, 0.03);
    NEAR(a.pos.y, -5.4, 0.03);
    NEAR(a.length, 5.0, 0.02);
    NEAR(a.width, 1.95, 0.02);
    NEAR(a.height, 1.75, 0.02);
    // Front and rear not known: the box is measured all the same.
    const Actor either = shown(boxed(1.2f, 1.57f, body));
    CHECK(either.front == 0);
    NEAR(either.pos.x, a.pos.x, 0.03);
    NEAR(either.length, 5.0, 0.02);
    // Nothing known: the width still counts, the place follows from the nearest point.
    const Actor b = shown(boxed(0, kInf, body));
    NEAR(b.width, 1.95, 0.02);
    NEAR(b.length, 1.95, 0.02);
    NEAR(b.pos.x, 1.7 + 15 + 1.0, 0.25);
    NEAR(b.pos.y, -6.3, 0.1);                                  // behind that point, as we look at it
    // No box, or nonsense in it: as if there were none.
    const Actor none = shown(boxed(1.2f, 0.2f, {}));
    for (const Track::Body& bad : {Track::Body{1.3f, 0.6f, NAN, 1.9f, 1.7f}, Track::Body{90, 0.6f, 5, 1.9f, 1.7f}, Track::Body{1.3f, -40, 5, 1.9f, 1.7f}, Track::Body{NAN, 0, 5, 1.9f, 1.7f}}) {
        const Actor c = shown(boxed(1.2f, 0.2f, bad));
        NEAR(length2(c.pos - none.pos), 0, 0.01);
        NEAR(c.length, none.length, 0.01);
    }
}

/// The clock of a replay stands still or runs faster than the display: everybody stays where he was recorded.
void replayPace() {
    for (const float pace : {0.0f, 1.0f, 2.0f, 4.0f, 8.0f}) {
        Player p;
        LiveState s = road(28).add(CAR, 150, -3.5f, -50).at(0);
        p.run(s, 0.25f);
        s.tracks[0].x -= 0.25f * 50;
        const double begin = p.scene.travelled;
        float worst = 0, driven = 0;
        bool  steady = true;
        for (int i = 0; i < 300 && s.tracks[0].x > 10; ++i) {
            s.t = p.t += static_cast<double>(pace * kPicture);
            s.tracks[0].x -= 50 * pace * kPicture;
            driven += 28 * pace * kPicture;
            p.scene.update(&s, kPicture);
            const Actor& a = p.only();
            worst = std::max(worst, std::fabs(a.pos.x - 0.5f * a.length - kLensToBumper - s.tracks[0].x));
            steady = steady && (i < 5 || a.alpha == 1);
        }
        CHECK(worst < 1 && steady);
        NEAR(p.scene.travelled - begin, driven, 1);
    }
}

void nothingKnown() {
    Scene s;
    for (int i = 0; i < 60; ++i) s.update(nullptr, kPicture);
    CHECK(s.actors().empty() && s.lines().empty() && s.path_alpha == 0 && s.road_alpha == 0 && s.travelled == 0);
    Player p;
    p.run(road(20).add(CAR, 30, 0).at(0), 1);
    for (int i = 0; i < 30; ++i) p.scene.update(nullptr, kPicture);
    CHECK(p.scene.actors().empty() && p.scene.lines().empty());
}

bool sane(const Scene& s) {
    bool ok = std::isfinite(s.speed + s.accel + s.lateral + s.curvature + s.brake + s.path_length + s.path_alpha + s.road_alpha + s.road_reach) &&
              std::isfinite(s.travelled) && s.speed >= 0 && s.path_length <= 100 && std::isfinite(s.pathAt(30)) && s.actors().size() <= 40;
    for (const V4& e : {s.left_edge, s.right_edge}) ok = ok && std::isfinite(e.x + e.y + e.z + e.w);
    for (const Actor& a : s.actors()) {
        ok = ok && std::isfinite(a.pos.x + a.pos.y + a.heading + a.travelled + a.speed + a.brake + a.lead + a.focus + a.certainty) &&
             a.alpha >= 0 && a.alpha <= 1 && a.length > 0.2f && a.length < 19 && a.width > 0.3f && a.width < 3 && a.height > 0.9f && a.height < 4.1f;
    }
    for (const ShownLine& l : s.lines()) ok = ok && std::isfinite(l.line.at(60) + l.alpha + l.dash + l.line.x_end) && l.alpha >= 0 && l.alpha <= 1;
    return ok;
}

/// Random values and random places of NaN, infinity and nonsense in everything the view reads.
void brokenInput() {
    std::mt19937 random(7);
    const float bad[] = {NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 0, -1, 1e-30f, 3};
    Player p;
    bool ok = true;
    for (int round = 0; round < 4000; ++round) {
        const auto& names = sceneNames();
        LiveState s = sceneNamed(names[random() % names.size()]).at(100 + round * 0.02);
        const auto spoil = [&](float& v) { if (random() % 6 == 0) v = bad[random() % std::size(bad)]; };
        for (float* v : {&s.ego.speed, &s.ego.accel, &s.ego.lateral, &s.ego.yaw_rate, &s.ego.speed_sigma, &s.lanes.width, &s.lanes.curvature, &s.headway}) spoil(*v);
        for (LaneLine* l : {&s.lanes.left, &s.lanes.right, &s.lanes.left2, &s.lanes.right2})
            for (float* v : {&l->c0, &l->c1, &l->c2, &l->c3, &l->x_begin, &l->x_end, &l->confidence}) spoil(*v);
        for (Track& o : s.tracks) {
            for (float* v : {&o.x, &o.y, &o.vx, &o.vy, &o.ax, &o.width, &o.height, &o.length, &o.ttc, &o.heading, &o.heading_sigma, &o.body.ahead, &o.body.right,
                             &o.body.length, &o.body.width, &o.body.height}) spoil(*v);
            if (random() % 9 == 0) o.id = random() % 4;
            if (random() % 9 == 0) o.cls = static_cast<ObjClass>(random() % 9);
        }
        if (random() % 20 == 0) s.t = static_cast<double>(bad[random() % std::size(bad)]);
        if (random() % 20 == 0) s.lead_id = 12345;
        p.scene.update(random() % 30 ? &s : nullptr, random() % 10 ? 0.02f : bad[random() % std::size(bad)]);
        ok = ok && sane(p.scene);
    }
    CHECK(ok);
    // It recovers completely.
    p.t = 5000;
    p.run(road(20).add(CAR, 30, 0).at(0), 1);
    CHECK(p.scene.actors().size() == 1 && p.scene.lines().size() == 4);
    NEAR(p.scene.speed, 20, 0.1);
}

} // namespace

int main() {
    fades();
    smoothBetweenMeasurements();
    newNumbers();
    changedClass();
    withoutFront();
    measuredHeadings();
    measuredBodies();
    certainty();
    lamps();
    alertsAndPath();
    lines();
    ownMovement();
    jumpInTime();
    replayPace();
    nothingKnown();
    brokenInput();
    return REPORT();
}
