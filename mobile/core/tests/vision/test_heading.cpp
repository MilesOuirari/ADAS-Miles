/// Directions of road users: solid boxes that stand, drive, turn and cross on a flat road, with the
/// noise of a real detector and a network that sometimes takes the front for the rear.
#include "check.hpp"
#include "miles/road.hpp"
#include "miles/tracker.hpp"
#include <algorithm>
#include <functional>
#include <random>

using namespace miles;

namespace {

constexpr float kPi = 3.14159265f;
float wrap(float a) { return std::remainder(a, 2 * kPi); }

/// Moves on the road; x ahead, y right, h clockwise, all in the frame where we were at the start.
struct Mover {
    float x = 30, y = 0, h = 0, speed = 0, turn = 0;
    ObjClass cls = ObjClass::CAR;
    float length = 4.4f, width = 1.83f, height = 1.45f;
};

struct World {
    Intrinsics cam{1280, 960, 1000, 1000, 639.5f, 479.5f};
    CameraPose pose;
    Tracker    tracker;
    EgoMotion  ego;
    float x = 0, y = 0, h = 0;                                    ///< Our lens
    Time  t = 50;
    std::mt19937 random{3};
    float net_sigma = 0;                                          ///< 0 = the network says nothing about directions
    float reversed = 0;                                           ///< Share of its looks with front for rear
    float shares = 0;                                             ///< Of the right direction in Detection::facing, the rest for the opposite one
    bool  sizes = false;                                          ///< The network gives sizes
    float swell = 0;                                              ///< Its box slowly grows and shrinks by this share, as in the dark
    bool  dark = false;
    float hidden = 0;                                             ///< Share of its height that something in front of it hides below: it seems to stand further away
    bool  cuts = false;                                           ///< What leaves the picture is still found as long as a part is inside
    Mover it;

    World() {
        pose.height = 1.3f; pose.valid = true; pose.progress = 1;
        ego.speed_sigma = 0.1f;
    }

    /// Place and direction seen from us now.
    void local(float& ahead, float& right, float& heading) const {
        const float dx = it.x - x, dy = it.y - y;
        ahead = dx * std::cos(h) + dy * std::sin(h);
        right = dy * std::cos(h) - dx * std::sin(h);
        heading = wrap(it.h - h);
    }

    bool see(Detection& d) {
        float ahead, right, heading;
        local(ahead, right, heading);
        Box b{1e9f, 1e9f, -1e9f, -1e9f};
        for (float a : {-0.5f, 0.5f}) for (float c : {-0.5f, 0.5f}) for (float z : {0.0f, 1.0f}) {
            const float l = a * it.length, w = c * it.width;
            float u, v;
            if (!RoadView{cam, pose, 0}.toPixel(ahead + l * std::cos(heading) - w * std::sin(heading), right + l * std::sin(heading) + w * std::cos(heading), z * it.height, u, v)) return false;
            b = {std::min(b.x0, u), std::min(b.y0, v), std::max(b.x1, u), std::max(b.y1, v)};
        }
        const float grow = swell * std::sin(2.5f * static_cast<float>(t)), wide = grow * b.width() / 2, tall = grow * b.height();
        b.x0 -= wide; b.x1 += wide; b.y0 -= tall;
        b.y1 -= hidden * b.height();
        std::normal_distribution<float> n(0, 1);
        for (float* e : {&b.x0, &b.y0, &b.x1, &b.y1}) *e += 0.6f * n(random);
        if (b.x0 < 0 || b.x1 > 1279 || b.y1 > 959) {
            if (!cuts || b.x0 > 1240 || b.x1 < 39) return false;
            b = {std::max(b.x0, 0.0f), std::max(b.y0, 0.0f), std::min(b.x1, 1279.0f), std::min(b.y1, 959.0f)};
            d.truncated = true;
        }
        d.box = b;
        d.cls = it.cls;
        d.score = 0.8f;
        d.dark = dark;
        if (net_sigma > 0) {
            d.heading = wrap(heading - std::atan2(right, ahead) + net_sigma * n(random));
            if (std::uniform_real_distribution<float>(0, 1)(random) < reversed) d.heading = wrap(d.heading + kPi);
            d.heading_sigma = net_sigma;
            if (shares > 0) {
                const int k = static_cast<int>(std::lround((d.heading + 2 * kPi) * 16 / (2 * kPi))) % 16;
                d.facing[static_cast<size_t>(k)] = shares;
                d.facing[static_cast<size_t>((k + 8) % 16)] = 1 - shares;
            }
        }
        if (sizes) { d.length = it.length; d.width = it.width; d.height = it.height; }
        return true;
    }

    /// The only track, or null.
    Track track{};
    const Track* step(float dt = 0.05f) {
        t += dt;
        ego.t = t;
        for (int i = 0; i < 5; ++i) {
            h += ego.yaw_rate * dt / 5;
            x += ego.speed * dt / 5 * std::cos(h);
            y += ego.speed * dt / 5 * std::sin(h);
            it.h += it.turn * dt / 5;
            it.x += it.speed * dt / 5 * std::cos(it.h);
            it.y += it.speed * dt / 5 * std::sin(it.h);
        }
        Detection d;
        std::vector<Detection> all;
        if (see(d)) all.push_back(d);
        tracker.update(t, cam, pose, ego, {}, all);
        const std::vector<Track> now = tracker.tracks(t);
        if (now.empty()) return nullptr;
        track = now.front();
        return &track;
    }
    float truth() const { float a, r, heading; local(a, r, heading); return heading; }
};

struct Result { int known = 0, looks = 0, wrong = 0, jumps = 0; float worst = 0, first = -1; };

/// Only how it stands is known, not which end is the front.
bool eitherWay(const Track& o) { return std::isfinite(o.heading_sigma) && o.heading_sigma > 1; }

/// In the dark the network tells how a vehicle stands, but takes the front for the rear.
void darken(World& w) { w.dark = true; w.net_sigma = 0.25f; w.shares = 0.5f; w.reversed = 0.5f; }

/// Drives for a while and compares every answer with the truth. Wrong: more than 35 degrees off.
Result drive(World& w, float seconds) {
    Result r;
    float last = 0, before = 0;
    bool  had = false;
    const Time begin = w.t;
    for (int i = 0; i < static_cast<int>(seconds / 0.05f); ++i) {
        const Track* o = w.step();
        if (!o) { had = false; continue; }
        ++r.looks;
        if (!(o->heading_sigma < 0.5f)) { had = false; continue; }
        const float off = std::fabs(wrap(o->heading - w.truth()));
        ++r.known;
        if (r.first < 0) r.first = static_cast<float>(w.t - begin);
        r.wrong += off > 0.6f;
        r.worst = std::max(r.worst, off);
        if (had && std::fabs(wrap(o->heading - last - (w.truth() - before))) > 0.6f) ++r.jumps;
        last = o->heading;
        before = w.truth();
        had = true;
    }
    return r;
}

void drivingAhead() {
    World w;
    w.ego.speed = 14;
    w.it = {30, 0, 0, 14, 0};
    const Result r = drive(w, 4);
    CHECK(r.known > 0.7f * static_cast<float>(r.looks) && r.wrong == 0 && r.jumps == 0);
    CHECK(r.worst < 0.3f);
}

/// Coming towards us in the dark: until its movement is plain nothing is said about front and rear, and never the wrong thing.
void oncoming() {
    for (const float speed : {7.0f, 14.0f, 25.0f}) {
        World w;
        darken(w);
        w.ego.speed = speed;
        w.it = {110, -3.5f, kPi, speed, 0};
        const Result r = drive(w, 44 / speed);
        CHECK(r.wrong == 0 && (speed < 10 || r.known > 0.15f * static_cast<float>(r.looks)));
    }
}

void crossing() {
    for (float side : {-1.0f, 1.0f}) {
        World w;
        w.it = {25, -side * 12, side * kPi / 2, 7, 0};
        const Result r = drive(w, 3);
        CHECK(r.known > 0.5f * static_cast<float>(r.looks) && r.wrong == 0 && r.jumps == 0);
    }
}

/// A car that turns off in front of us: the heading goes along with it, in the dark too.
void turning() {
    for (bool dark : {false, true}) {
        World w;
        w.ego.speed = 6;
        w.net_sigma = 0.25f;
        if (dark) darken(w);
        w.it = {22, 0, 0, 6, 0};
        drive(w, 2);
        w.it.turn = 0.6f;
        const Result r = drive(w, 2.4f);
        CHECK(r.known > 0.8f * static_cast<float>(r.looks) && r.jumps == 0);
        CHECK(r.worst < 0.55f);
        CHECK(std::fabs(wrap(w.track.heading - w.truth())) < 0.45f);
    }
}

/// While we turn a standing car keeps its direction on the road.
void weTurn() {
    World w;
    w.net_sigma = 0.25f;
    w.ego.speed = 5;
    w.ego.yaw_rate = 0.25f;
    w.it = {28, 9, 0.4f, 0, 0};
    const Result r = drive(w, 1.4f);
    CHECK(r.known > 0.5f * static_cast<float>(r.looks) && r.wrong == 0 && r.jumps == 0);
    // The network falls silent: what is known turns with the road.
    w.net_sigma = 0;
    w.ego.yaw_rate = 0.45f;
    const Result later = drive(w, 1.4f);
    CHECK(later.looks > 20 && later.known == later.looks && later.worst < 0.35f);
}

/// Standing: movement says nothing, so without the network nothing is claimed.
void standing() {
    for (float speed : {0.0f, 8.0f}) {
        World w;
        w.ego.speed = speed;
        w.it = {40, 3.2f, 0, 0, 0};
        const Result r = drive(w, 3);
        CHECK(r.looks > 30 && r.known < 0.1f * static_cast<float>(r.looks));
    }
}

/// Parked cars with a network that takes the front for the rear in a quarter of the looks.
void parked() {
    for (float h : {0.0f, kPi, 1.5f, -2.4f}) {
        World w;
        w.net_sigma = 0.3f;
        w.reversed = 0.25f;
        w.ego.speed = 7;
        w.it = {45, 4, h, 0, 0};
        const Result r = drive(w, 4);
        CHECK(r.known > 0.6f * static_cast<float>(r.looks));
        CHECK(r.jumps <= 1 && static_cast<float>(r.wrong) < 0.12f * static_cast<float>(r.looks));
        const float off = std::fabs(wrap(w.track.heading - w.truth()));
        CHECK(off < 0.25f);
    }
}

/// A network that doubts between front and rear says so: nothing is claimed until its looks agree.
void shares() {
    World w;
    w.net_sigma = 0.25f;
    w.shares = 0.5f;
    w.it = {30, 4, 1.2f, 0, 0};
    Result r = drive(w, 2);
    CHECK(r.known < 0.15f * static_cast<float>(r.looks));
    w.shares = 0.7f;                                              // a little more for the right one, look after look
    drive(w, 2);
    r = drive(w, 2);
    CHECK(r.known > 0.9f * static_cast<float>(r.looks) && r.wrong == 0);
}

/// Dark, and it stands: the axis is known, the front is not, and the whole vehicle is still there.
void eitherEnd() {
    for (float h : {0.0f, kPi, 0.9f, -2.0f}) {
        World w;
        darken(w);
        w.ego.speed = 5;
        w.it = {38, 4, h, 0, 0};
        const Result r = drive(w, 2);
        CHECK(r.known == 0);
        for (int i = 0; i < 40; ++i) {
            const Track* o = w.step();
            CHECK(o && eitherWay(*o) && o->body.length > 0);
            if (!o) return;
            const float off = std::fabs(wrap(o->heading - w.truth()));
            CHECK(std::min(off, kPi - off) < 0.3f);
        }
    }
}

/// The box of a car that stands facing us grows and shrinks in the dark: it must not seem to drive along with us.
void swelling() {
    for (const float x : {35.0f, 60.0f, 80.0f, 110.0f}) for (const float swell : {0.06f, 0.12f}) for (int k = 0; k < 6; ++k) {
        World w;
        darken(w);
        w.t += 0.4 * k;
        w.swell = swell;
        w.ego.speed = 9;
        w.it = {x, 3, kPi, 0, 0};
        const Result r = drive(w, (x - 15) / 9);
        CHECK(r.looks > 20 && r.wrong == 0);
    }
}

/// While the foot of a standing car comes into sight it seems to come nearer much faster than it does. At night, when its
/// box wanders as well, that must hardly ever turn it round.
void appearing() {
    int wrong = 0, looks = 0;
    for (const float x : {50.0f, 60.0f}) for (const float hidden : {0.35f, 0.5f}) for (unsigned k = 0; k < 8; ++k) {
        World w;
        darken(w);
        w.random.seed(k);
        w.t += 0.3 * k;
        w.swell = 0.06f;
        w.ego.speed = 13;
        w.it = {x, 5, 0, 0, 0};
        for (int i = 0; i <= 70; ++i) {
            w.hidden = hidden * std::max(0.0f, 1 - static_cast<float>(i) / 50);
            const Track* o = w.step();
            if (!o) continue;
            ++looks;
            wrong += o->heading_sigma < 0.5f && std::fabs(wrap(o->heading - w.truth())) > 0.6f;
        }
    }
    CHECK(looks > 1500 && wrong < looks / 50);
}

/// The same boxes of the same car, whose front only its movement tells: at night the answer takes longer.
void laterAtNight() {
    float first[2];
    for (const bool dark : {false, true}) {
        World w;
        darken(w);
        w.dark = dark;
        w.ego.speed = 14;
        w.it = {45, 0, 0, 14, 0};
        const Result r = drive(w, 6);
        CHECK(r.first > 0 && r.wrong == 0);
        first[dark] = r.first;
    }
    CHECK(first[1] > first[0] + 0.1f);
}

/// An answer is taken back as soon as the movement speaks against it.
void takenBack() {
    World w;
    darken(w);
    w.ego.speed = 6;
    w.it = {25, 0, 0, 6, 0};
    drive(w, 3);
    CHECK(w.track.heading_sigma < 0.5f);
    w.it.speed = -7;
    drive(w, 1);
    CHECK(eitherWay(w.track) || std::fabs(w.track.heading) > 2);
}

/// Movement beats a network that is wrong in most of its looks.
void movementWins() {
    World w;
    w.net_sigma = 0.3f;
    w.reversed = 0.7f;
    w.ego.speed = 14;
    w.it = {30, 0, 0, 14, 0};
    drive(w, 1.5f);
    const Result r = drive(w, 4);
    CHECK(r.known > 0.8f * static_cast<float>(r.looks) && r.wrong == 0);
}

/// Tail lights by night: one car is taken for turned round in every single look, and the network is certain.
/// It is alone in that, so its movement decides. A standing one stays wrong: nothing contradicts.
void alwaysTurnedRound() {
    for (const float distance : {20.0f, 45.0f}) {
        World w;
        w.net_sigma = 0.1f;
        w.shares = 0.99f;
        w.reversed = 1;
        w.ego.speed = 14;
        w.it = {distance, 0, 0, 14, 0};
        drive(w, 3);
        const Result r = drive(w, 3);
        CHECK(r.known > 0.9f * static_cast<float>(r.looks) && r.wrong == 0);
    }
    World w;
    w.net_sigma = 0.1f;
    w.shares = 0.99f;
    w.ego.speed = 8;
    w.it = {60, 3, kPi, 0, 0};                                    // stands and faces us: known, and it stays known
    drive(w, 1);
    const Result r = drive(w, 3);
    CHECK(r.known == r.looks && r.wrong == 0 && r.looks > 50);
}

void people() {
    World w;                                                      // crosses in front of us
    w.it = {12, -3, kPi / 2, 1.4f, 0, ObjClass::PERSON, 0.4f, 0.6f, 1.75f};
    Result r = drive(w, 3);
    CHECK(r.known > 0.2f * static_cast<float>(r.looks) && r.wrong == 0);
    World s;                                                      // stands and looks at the road
    s.net_sigma = 0.4f;
    s.it = {12, 3, -kPi / 2, 0, 0, ObjClass::PERSON, 0.4f, 0.6f, 1.75f};
    r = drive(s, 3);
    CHECK(r.known > 0.8f * static_cast<float>(r.looks) && r.wrong == 0);
}

/// The corners of the whole vehicle fill the box in the picture.
void bodies() {
    for (float h : {0.0f, 0.5f, 1.4f, 2.6f, -2.2f, -0.9f}) for (bool sizes : {false, true}) {
        World w;
        w.net_sigma = 0.1f;
        w.sizes = sizes;
        w.it = {18, 2.5f, h, 0, 0};
        if (sizes) { w.it.length = 5.2f; w.it.width = 2.0f; w.it.height = 1.9f; }
        drive(w, 2);
        const Track& o = w.track;
        CHECK(o.body.length > 0);
        if (!(o.body.length > 0)) continue;
        const float cx = o.x + VehicleShape().lens_to_bumper + o.body.ahead, cy = o.y - VehicleShape().lens_offset + o.body.right;
        Box b{1e9f, 1e9f, -1e9f, -1e9f};
        for (float a : {-0.5f, 0.5f}) for (float c : {-0.5f, 0.5f}) for (float z : {0.0f, 1.0f}) {
            const float l = a * o.body.length, s = c * o.body.width;
            float u = 0, v = 0;
            CHECK((RoadView{w.cam, w.pose, 0}.toPixel(cx + l * std::cos(o.heading) - s * std::sin(o.heading), cy + l * std::sin(o.heading) + s * std::cos(o.heading), z * o.body.height, u, v)));
            b = {std::min(b.x0, u), std::min(b.y0, v), std::max(b.x1, u), std::max(b.y1, v)};
        }
        NEAR(b.x0, o.box.x0, 0.06f * o.box.width() + 2);
        NEAR(b.x1, o.box.x1, 0.06f * o.box.width() + 2);
        NEAR(b.y0, o.box.y0, 0.10f * o.box.height() + 2);
        NEAR(b.y1, o.box.y1, 0.10f * o.box.height() + 2);
        if (sizes) { NEAR(o.body.length, 5.2, 0.9); NEAR(o.body.width, 2.0, 0.35); NEAR(o.body.height, 1.9, 0.3); }
    }
}

/// Passing a trailer in the next lane: when its near end leaves the picture the whole of it stays in its lane.
void leaving() {
    for (float side : {-1.0f, 1.0f}) for (float length : {4.6f, 7.0f, 11.0f}) {
        World w;
        w.net_sigma = 0.1f;
        w.sizes = w.cuts = true;
        w.it = {24, 3.3f * side, 0, 0, 0, ObjClass::TRUCK, length, 2.2f, 2.6f};
        w.ego.speed = 3;
        int cut = 0;
        while (w.it.x - length / 2 - w.x > 2.6f) {
            const Track& o = w.track;
            if (!w.step()) continue;
            CHECK(o.body.length > 0);
            NEAR(o.y - VehicleShape().lens_offset + o.body.right, w.it.y, 1.0);
            if (o.box.x0 < 8 || o.box.x1 > 1271) ++cut;
        }
        CHECK(cut > 20);
    }
}

/// Nothing breaks on nonsense from the network.
void nonsense() {
    World w;
    w.net_sigma = 0.3f;
    for (int i = 0; i < 60; ++i) {
        Detection d;
        w.see(d);
        const float bad[] = {NAN, INFINITY, -INFINITY, 1e9f, 0, -5};
        d.heading = bad[i % 6];
        d.heading_sigma = bad[(i / 6) % 6];
        d.length = bad[(i / 2) % 6]; d.width = bad[(i / 3) % 6]; d.height = bad[(i / 5) % 6];
        w.t += 0.05;
        w.tracker.update(w.t, w.cam, w.pose, w.ego, {}, {d});
        for (const Track& o : w.tracker.tracks(w.t)) {
            CHECK(std::isfinite(o.heading) && std::fabs(o.heading) < 3.2f && o.heading_sigma > 0);
            CHECK(std::isfinite(o.body.ahead + o.body.right + o.body.length + o.body.width + o.body.height));
        }
    }
}

} // namespace

int main() {
    drivingAhead();
    oncoming();
    crossing();
    turning();
    weTurn();
    standing();
    parked();
    shares();
    eitherEnd();
    swelling();
    appearing();
    laterAtNight();
    takenBack();
    movementWins();
    alwaysTurnedRound();
    people();
    bodies();
    leaving();
    nonsense();
    return REPORT();
}
