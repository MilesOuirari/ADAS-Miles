/// Scripted situations for the warnings: those that need one, and those that must stay silent.

#include "check.hpp"
#include "scenes.hpp"
#include "../../src/drive/braking.hpp"
#include <string>

using namespace scenes;

namespace {

constexpr AlertKind  CLOSING = AlertKind::CLOSING_IN, CLOSE = AlertKind::TOO_CLOSE, PERSON = AlertKind::PERSON_AHEAD,
                     SPEEDING = AlertKind::SPEEDING, DRIFT = AlertKind::LANE_DRIFT, MOVED = AlertKind::LEAD_MOVED, VIEW = AlertKind::LIMITED_VIEW;
constexpr AlertLevel CAUTION = AlertLevel::CAUTION, CRITICAL = AlertLevel::CRITICAL;
constexpr int kSeeds = 25;

int situations = 0;

/// Runs a situation with different noise each time and gives every result to `test`.
template <class Test>
void situation(const char* name, const Scene& scene, float seconds, Test test) {
    ++situations;
    const int before = check::failed;
    for (int i = 0; i < kSeeds && check::failed == before; ++i) {
        Scene s = scene;
        s.seed = static_cast<uint32_t>(100 + i);
        test(s.run(seconds));
        if (check::failed == before) continue;
        std::printf("  in: %s (%d):", name, i);
        for (const Shown& b : s.begins) std::printf("  %.1f s kind %d level %d", b.t, static_cast<int>(b.kind), static_cast<int>(b.level));
        std::printf("  contact %.1f s\n", s.contact);
    }
}
void silent(const char* name, const Scene& scene, float seconds) {
    situation(name, scene, seconds, [](const Scene& s) { CHECK(s.all.empty()); });
}
/// How long before the contact the critical alert came, over all runs.
class Times {
public:
    void add(const Scene& s, AlertKind k) { t_.push_back(s.contact - s.first(k, CRITICAL)); }
    /// Usually at least `median`, even with unlucky noise and dropouts `worst`.
    void check(const char* name, float median, float worst) {
        std::sort(t_.begin(), t_.end());
        std::printf("critical before contact, %-26s median %.1f s, worst %.1f s\n", name, t_[t_.size() / 2], t_[0]);
        CHECK(t_[t_.size() / 2] >= median);
        CHECK(t_[0] >= worst);
    }
private:
    std::vector<float> t_;
};

/// Exactly these new alerts, in any order of time.
bool only(const Scene& s, AlertKind k, int least, int most) {
    const int n = s.count(k);
    return n >= least && n <= most && n == static_cast<int>(s.begins.size());
}

/// A driver who reacts `delay` seconds after the first critical alert.
auto reactsToAlert(float delay, float braking) {
    return [=, alert = -1.0f](const Scene& s) mutable {
        if (alert < 0 && s.alerted(CLOSING) && s.now.alert.level == CRITICAL) alert = s.t;
        return alert >= 0 && s.t > alert + delay ? -braking : 0.0f;
    };
}
/// A normal driver following car 0 with a time gap.
auto follows(float gap_seconds, float comfortable = 2.5f) {
    return [=](const Scene& s) {
        const float gap = std::max(0.5f, s.trueGap(0)), v = s.own;
        const float lead = s.actors[0].now_speed;
        const float wish = 2 + v * gap_seconds + std::max(0.0f, v * (v - lead) / (2 * std::sqrt(1.5f * comfortable)));
        return std::clamp(1.5f * (1 - std::pow(v / kmh(135), 4.0f) - wish * wish / (gap * gap)), -4.0f, 1.5f);
    };
}

void brakingFormula() {
    // Standing obstacle: v² / 2s behind the reaction way, 1 m left.
    NEAR(brakingNeeded({61, 20, 0, 0, 0}, 1), 400.0 / (2 * 40), 0.01);
    // Slower vehicle: only the difference counts.
    NEAR(brakingNeeded({31, 30, 0, 20, 0}, 1), 100.0 / (2 * 20), 0.01);
    CHECK(brakingNeeded({30, 20, 0, 21, 0}, 1) == 0);
    // Same speed, the other one brakes to a stop: both end in the same place minus the reaction way.
    NEAR(brakingNeeded({21, 20, 0, 20, -4}, 1), 400.0 / (2 * (20 + 50 - 20)), 0.05);
    // Close behind somebody who brakes: his braking plus our speed difference.
    NEAR(brakingNeeded({11, 20, 0, 18, -1.5f}, 0), 1.5 + 4.0 / 20, 0.01);
    // The more it speeds up, the less is needed.
    CHECK(brakingNeeded({20, 20, 0, 12, 1}, 1) < brakingNeeded({20, 20, 0, 12, 0}, 1));
    CHECK(brakingNeeded({3, 20, 0, 0, 0}, 1) >= 99);
    CHECK(brakingNeeded({5, 5, -4, 0, 0}, 2) == 0);          // stops in time already
    CHECK(brakingNeeded({1, 5, -4, 0, 0}, 2) >= 99);
    // Numerically: braking that hard really keeps 1 m, a little less does not.
    for (const Approach& a : {Approach{40, 25, 0.5f, 22, -5}, Approach{60, 30, -1, 15, 0}, Approach{25, 14, 0, 14, -8}, Approach{80, 36, 0, 25, -2}}) {
        const float needed = brakingNeeded(a, 1);
        for (float f : {1.0f, 0.9f}) {
            float own = a.speed, other = a.other_speed, gap = a.gap, least = gap;
            for (float t = 0; t < 40; t += 0.001f) {
                own = std::max(0.0f, own + 0.001f * (t < 1 ? a.accel : -needed * f));
                other = std::max(0.0f, other + 0.001f * a.other_accel);
                gap += 0.001f * (other - own);
                least = std::min(least, gap);
            }
            if (f == 1.0f) NEAR(least, 1, 0.1); else CHECK(least < 0.9f);
        }
    }
}

void closingIn() {
    Scene s;
    // 1 The car ahead brakes hard on the motorway, nobody reacts.
    s.speed = kmh(120);
    s.actors = {car(55, kmh(120), between(5, 60, -6))};
    Times hard;
    situation("lead brakes hard", s, 12, [&](const Scene& r) {
        hard.add(r, CLOSING);
        CHECK(r.first(CLOSING) > 5);
        CHECK(only(r, CLOSING, 1, 2));
    });
    hard.check("lead brakes with 6 m/s2", 3, 2.4f);
    // 2 The same, and the driver brakes when warned: no contact, the alert ends and does not return.
    s.driver = reactsToAlert(1.0f, 8);
    situation("lead brakes hard, driver reacts", s, 25, [](const Scene& r) {
        CHECK(r.contact > 1e8f && r.last(CLOSING) < 13);
        CHECK(r.count(CLOSING) <= 2 && r.count(CLOSING, CRITICAL) == 1);
        CHECK(!r.all.empty() && r.all.back().level == AlertLevel::CAUTION);      // braking already lowers the urgency
    });
    s = Scene();
    // 3 End of a traffic jam.
    s.speed = kmh(100);
    s.actors = {car(300, 0)};
    s.actors[0].appears = 6;                             // 133 m before it
    Times jam;
    situation("standing traffic", s, 12, [&](const Scene& r) { jam.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    jam.check("standing at 100 km/h", 3.2f, 2.4f);
    // 4 Standing traffic behind a bend, seen late.
    s.speed = kmh(80);
    s.actors = {car(200, 0)};
    s.actors[0].appears = 6.8f;                          // 49 m before it
    Times late;                                          // 0.7 s pass until the distance is reliable
    situation("standing traffic seen late", s, 10, [&](const Scene& r) { late.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    late.check("seen 2.2 s before", 1.2f, 0.6f);
    // 5 Red light in town, the driver sleeps.
    s.speed = kmh(50);
    s.actors = {car(110, 0)};
    Times town;
    int hints = 0;
    situation("standing car in town", s, 9, [&](const Scene& r) {
        town.add(r, CLOSING);
        hints += r.first(CLOSING, CAUTION) < r.first(CLOSING, CRITICAL);
        CHECK(r.contact - r.first(CLOSING) < 4.2f);
        CHECK(only(r, CLOSING, 1, 2));
    });
    town.check("standing at 50 km/h", 2.2f, 1.4f);
    CHECK(hints > kSeeds / 2);                           // mostly a hint before the full alert
    // 6 Lorry on the motorway.
    s.speed = kmh(130);
    s.actors = {car(200, kmh(80))};
    s.actors[0].cls = ObjClass::TRUCK;
    Times lorry;
    situation("slow lorry", s, 18, [&](const Scene& r) {
        lorry.add(r, CLOSING);
        CHECK(r.contact - r.first(CLOSING) < 5);
        CHECK(only(r, CLOSING, 1, 2));
    });
    lorry.check("lorry 50 km/h slower", 2.2f, 1.4f);
    // 7 Getting closer with a growing difference: a hint early, long before it is critical.
    s.speed = kmh(70);
    s.actors = {car(28, kmh(70), between(4, 60, -3.2f))};
    int early = 0;
    situation("lead slows down", s, 10, [&](const Scene& r) {
        early += r.contact - r.first(CLOSING, CAUTION) > 2.2f;
        CHECK(r.first(CLOSING) > 4 && r.contact - r.first(CLOSING) > 1.6f);
        CHECK(only(r, CLOSING, 1, 2));
    });
    CHECK(early > kSeeds * 3 / 4);
    // 8 Somebody cuts in and brakes.
    s.speed = kmh(100);
    s.actors = {car(22, kmh(97), between(4.5f, 60, -5), glide(2, 4, -3.5f, 0))};
    situation("cuts in and brakes", s, 10, [](const Scene& r) {
        CHECK(r.first(CLOSING, CRITICAL) > 4.4f && r.first(CLOSING, CRITICAL) < 6.5f);
        CHECK(r.contact - r.first(CLOSING, CRITICAL) > 1);
    });
    // 9 The car ahead swerves around standing traffic: a second reason soon after the first.
    s.speed = kmh(80);
    s.actors = {car(30, kmh(80), between(3, 4.2f, -6), glide(5.4f, 6.4f, 0, -3.5f)), car(260, 0)};
    s.actors[1].appears = 6.0f;
    s.driver = [](const Scene& r) { return r.t > 4 && r.t < 5.6f ? -3.5f : 0.0f; };
    situation("second danger right after the first", s, 16, [](const Scene& r) {
        CHECK(r.contact - r.first(CLOSING, CRITICAL) > 1.5f);
        bool second = false;
        for (const Shown& b : r.begins) second = second || (b.kind == CLOSING && b.t > 6.5f && r.contact - b.t > 1.5f);
        CHECK(second);
    });
    s.driver = [](const Scene&) { return 0.0f; };
    // 10 Without GPS the own speed is unknown; the camera still sees what comes closer.
    s.speed = kmh(50);
    s.actors = {car(110, 0)};
    s.edit = [](LiveState& q, float) { q.ego.speed = 0; q.ego.speed_sigma = kInf; q.ego.accel = 0; };
    Times no_gps;
    situation("own speed unknown", s, 9, [&](const Scene& r) { no_gps.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    no_gps.check("50 km/h without GPS", 2.2f, 1.4f);
    s.edit = [](LiveState&, float) {};
    // 11 Motorcycle and bicycle count as well.
    s.actors = {car(80, kmh(15))};
    s.actors[0].cls = ObjClass::BICYCLE;
    Times bike;
    situation("cyclist", s, 10, [&](const Scene& r) { bike.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    bike.check("cyclist 35 km/h slower", 1.8f, 0.9f);
    // Both switches promise him: "vehicles" and "pedestrians and cyclists".
    s.settings.closing_in = false;
    situation("cyclist, only people wanted", s, 10, [&](const Scene& r) { CHECK(only(r, CLOSING, 1, 2)); });
    s.settings.person = false;
    silent("cyclist, neither wanted", s, 10);
    s.settings.closing_in = true;
    situation("cyclist, only vehicles wanted", s, 10, [&](const Scene& r) { CHECK(only(r, CLOSING, 1, 2)); });
    s.settings.person = true;
    s.actors[0].cls = ObjClass::MOTORCYCLE;              // not "people"
    s.settings.closing_in = false;
    silent("motorcycle, only people wanted", s, 10);
    s.settings.closing_in = true;
    // 12 Sensitivity moves the moment.
    s.actors = {car(110, 0)};
    float at[3] = {};
    int i = 0;
    for (float k : {0.7f, 1.0f, 1.3f}) {
        s.settings.closing_sensitivity = k;
        s.noise = 0;
        Scene r = s;
        r.run(9);
        at[i++] = r.contact - r.first(CLOSING, CRITICAL);
    }
    ++situations;
    std::printf("critical before contact at 50 km/h: later %.1f s, normal %.1f s, earlier %.1f s\n", at[0], at[1], at[2]);
    CHECK(at[0] + 0.3f < at[1] && at[1] + 0.3f < at[2]);
}

/// Traffic brakes in waves: the same car once more, while or shortly after the driver was warned of it.
void brakesAgain() {
    for (const float again : {8.0f, 8.5f, 9.0f, 10.0f, 11.0f, 13.0f}) {
        Scene s;
        s.speed = kmh(90);
        s.actors = {car(30, kmh(90), [=](float t) { return t >= 5 && t < 6.5f ? -7.0f : t >= again ? -8.0f : 0.0f; })};
        float alert = -1;
        s.driver = [=](const Scene& r) mutable {             // brakes when warned the first time, then believes that it is over
            if (alert < 0 && r.alerted(CLOSING) && r.now.alert.level == CRITICAL) alert = r.t;
            return alert >= 0 && r.t > alert + 0.8f && r.t < again && r.own > r.actors[0].now_speed - 0.5f ? -7.0f : 0.0f;
        };
        std::vector<float> before;                           // the contact, a new sound was heard [s]
        situation("the same car brakes again", s, again + 8, [&](const Scene& r) {
            CHECK(r.first(CLOSING, CRITICAL) < again && r.count(CLOSING, CRITICAL) <= 2);
            float sound = 1e9f;
            for (const Shown& a : r.begins) if (a.t > again && a.level == CRITICAL) sound = std::min(sound, a.t);
            before.push_back(r.contact - sound);
        });
        // One danger that hardly eased needs one sound, and a car can be hidden just then. Both are rare.
        std::sort(before.begin(), before.end());
        CHECK(before.size() == kSeeds && before[2] > 0.6f && before[kSeeds / 2] > 1.4f);
    }
}

/// The phone needs its time for every picture: the warning comes from what was seen before.
/// A second look contradicts: nothing comes nearer there. As soon as it does not any more, the warning comes.
void refuted() {
    Scene s;
    s.speed = kmh(70);
    s.actors = {car(110, 0)};
    s.edit = [](LiveState& q, float) { for (Track& o : q.tracks) o.refuted = true; };
    situation("refuted, stands there", s, 8, [](const Scene& r) { CHECK(r.count(CLOSING) == 0); });
    s.edit = [](LiveState& q, float t) { for (Track& o : q.tracks) o.refuted = t < 2.5f; };
    situation("refuted only at first", s, 8, [](const Scene& r) {
        const float at = r.first(CLOSING, CRITICAL);
        CHECK(r.first(CLOSING, CAUTION) >= 2.5f && at < 3.8f && r.contact - at > 1.5f);
    });
    // It says nothing about the distance to someone who drives along.
    s.edit = [](LiveState& q, float) { for (Track& o : q.tracks) o.refuted = true; };
    s.speed = kmh(100);
    s.actors = {car(16, kmh(100))};
    situation("refuted, but much too close", s, 10, [](const Scene& r) { CHECK(r.count(CLOSE) >= 1 && r.count(CLOSING) == 0); });
}

void lateResults() {
    for (const float latency : {0.15f, 0.3f, 0.45f}) {
        Scene s;
        s.latency = latency;
        s.speed = kmh(100);
        s.actors = {car(300, 0)};
        s.actors[0].appears = 6;
        Times jam;
        situation("standing traffic, late results", s, 12, [&](const Scene& r) { jam.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
        jam.check("standing, late results", 3.2f, 2.2f);
        s.edit = [](LiveState& q, float) { for (Track& o : q.tracks) { o.ttc_reliable = o.reliable; o.reliable = false; } };
        Times hill;
        situation("standing traffic behind a hill, late results", s, 12, [&](const Scene& r) { hill.add(r, CLOSING); });
        hill.check("behind a hill, late", 2.8f, 1.2f);
        s.edit = [](LiveState&, float) {};
        s.speed = kmh(50);
        s.actors = {car(110, 0)};
        s.actors[0].cls = ObjClass::PERSON;
        Times person;
        situation("person, late results", s, 9, [&](const Scene& r) { person.add(r, PERSON); CHECK(only(r, PERSON, 1, 2)); });
        person.check("person, late results", 2.1f, 1.2f);
    }
    // Hidden behind others is something else: nothing gets worse while nobody sees it.
    Scene s;
    s.speed = kmh(50);
    s.actors = {car(75, 0)};
    s.noise = 0;
    s.edit = [](LiveState& q, float t) { if (t > 1.2f) for (Track& o : q.tracks) o.unseen = t - 1.2f; };
    silent("hidden since far away", s, 5);
}

void closingInStaysSilent() {
    Scene s;
    // 13 Following with a normal gap while the speed of the traffic changes.
    s.speed = kmh(100);
    s.actors = {car(42, kmh(100), [](float t) { return 1.2f * std::sin(t / 4); })};
    s.driver = follows(1.4f);
    silent("following in dense traffic", s, 300);
    // 14 Stop and go.
    s.speed = kmh(20);
    s.actors = {car(12, kmh(20), [](float t) { const float u = std::fmod(t, 24.0f); return u < 6 ? 1.2f : u > 10 && u < 16 ? -1.5f : 0.0f; })};
    s.settings.lead_moved = false;                       // that one is meant for this
    silent("stop and go", s, 240);
    s.settings.lead_moved = true;
    // 15 Comfortable stop at a red light behind others.
    s.speed = kmh(50);
    s.actors = {car(75, 0)};
    s.driver = [](const Scene& r) { const float left = r.trueGap(0) - 4; return left < 45 ? -std::max(1.0f, r.own * r.own / (2 * std::max(0.5f, left))) : 0.0f; };
    silent("normal stop at a red light", s, 14);
    // 16 Cutting in closely but faster than us.
    s.driver = [](const Scene&) { return 0.0f; };
    s.speed = kmh(100);
    s.actors = {car(9, kmh(112), always(0), glide(1, 3, -3.5f, 0))};
    silent("cuts in and drives away", s, 12);
    // 17 Passing a lorry: we are out of its lane before it matters.
    s.speed = kmh(120);
    s.actors = {car(110, kmh(85), always(0), glide(3.5f, 6.5f, 0, 3.6f))};
    s.actors[0].cls = ObjClass::TRUCK;
    silent("overtaking", s, 14);
    // 18 The car ahead turns off while braking.
    s.speed = kmh(70);
    s.actors = {car(35, kmh(70), between(2, 5, -2.5f), glide(3.2f, 5, 0, 5))};
    s.driver = [](const Scene& r) { return r.t > 3 && r.t < 4.5f ? -2.0f : 0.0f; };
    silent("lead turns off", s, 10);
    // It brakes hard for a narrow turning, and we only pass because it will be gone.
    s.actors = {car(30, kmh(70), between(2, 5, -4.5f), glide(2.0f, 3.6f, 0, 5))};
    s.driver = [](const Scene&) { return 0.0f; };
    silent("lead turns off quickly", s, 8);
    // The whole queue brakes hard and our driver with it, a bit less than the car ahead: he has seen it.
    s.speed = kmh(100);
    s.actors = {car(17, kmh(100), between(1, 9, -6))};
    s.driver = [](const Scene& r) { return r.t >= 1 ? -5.0f : 0.0f; };
    situation("everybody brakes hard together", s, 8, [](const Scene& r) { CHECK(r.count(CLOSING) == 0); CHECK(r.contact > 1e8f); });
    s.driver = [](const Scene&) { return 0.0f; };
    // 19 Bend: parked cars and oncoming traffic seem to be in front of us for a moment.
    s.speed = kmh(60);
    s.curvature = always(1 / 120.0f);
    s.actors = {car(70, 0), car(95, 0), car(160, -kmh(60)), car(260, -kmh(70))};
    for (size_t i = 0; i < s.actors.size(); ++i) {
        const float beside = i < 2 ? 2.6f : -3.4f;
        s.actors[i].y = always(0);
        s.actors[i].path = [beside](float, float gap) { return gap > 25 && gap < (beside > 0 ? 38 : 60); };
    }
    s.edit = [](LiveState& q, float) {
        for (Track& o : q.tracks) { const float side = o.vx > -kmh(70) ? 2.6f : -3.4f; o.y += side + q.lanes.pathAt(o.x); o.vy += q.lanes.curvature * o.x * o.vx; }
        if (q.lead_id > 2) q.lead_id = 0;
    };
    silent("parked cars and oncoming traffic in a bend", s, 12);
    s.edit = [](LiveState&, float) {};
    s.curvature = always(0);
    // A parked car reaches into the lane; there is room to pass, although it counts as in our path.
    s.speed = kmh(50);
    s.actors = {car(90, 0, always(0), always(2.6f))};
    s.actors[0].path = [](float, float) { return true; };
    silent("parked car at the edge of the lane", s, 8);
    // 20 Phantom in a few pictures only.
    s.actors = {car(30, 0)};
    s.actors[0].appears = 0.5f; s.actors[0].leaves = 1.25f;
    silent("phantom", s, 4);
    // Reflection on the own bonnet: "a car" that jumps about one or two metres ahead of us.
    s.speed = kmh(43);
    s.actors = {car(1.4f, kmh(43))};
    s.actors[0].appears = 1;
    s.edit = [](LiveState& q, float t) {
        for (Track& o : q.tracks) { o.x = 1.4f + 0.7f * std::sin(5 * t); o.vx = 3.3f * std::cos(5 * t); o.reliable = true; }
    };
    silent("reflection on the bonnet", s, 12);
    s.edit = [](LiveState& q, float) { for (Track& o : q.tracks) { o.x = 1.4f; o.vx = 0; o.reliable = true; } };
    silent("steady reflection on the bonnet", s, 12);
    s.edit = [](LiveState&, float) {};
    s.speed = kmh(50);
    // 21 Distance not reliable, camera not calibrated, kind switched off.
    s.actors = {car(110, 0)};
    s.actors[0].reliable = false;
    silent("distance not reliable", s, 9);
    s.actors[0].reliable = true;
    s.edit = [](LiveState& q, float) { q.pose.valid = false; };
    silent("not calibrated", s, 9);
    s.edit = [](LiveState&, float) {};
    s.settings.closing_in = false;
    silent("closing in switched off", s, 9);
    s.settings.closing_in = true;
    // 22 Walking pace in a car park.
    s.speed = kmh(9);
    s.actors = {car(14, 0)};
    s.driver = [](const Scene& r) { return r.trueGap(0) < 2.2f ? -3.0f : 0.0f; };
    silent("parking", s, 12);
    // 23 The driver brakes firmly and early enough.
    s.speed = kmh(80);
    s.actors = {car(95, 0)};
    s.driver = [](const Scene& r) { const float left = r.trueGap(0) - 3; return left < 78 ? -std::max(1.0f, r.own * r.own / (2 * std::max(0.5f, left))) : 0.0f; };
    situation("driver brakes firmly", s, 14, [](const Scene& r) { CHECK(r.count(CLOSING, CRITICAL) == 0); CHECK(r.contact > 1e8f); });
}

/// The distance contradicts the flat road, time to contact is known: a hill, or a box that jumped.
void onlyTimeToContact() {
    const auto unsure = [](LiveState& q) { for (Track& o : q.tracks) { o.ttc_reliable = o.reliable; o.reliable = false; } };
    Scene s;
    s.speed = kmh(90);
    s.actors = {car(200, 0)};
    s.edit = [=](LiveState& q, float) { unsure(q); };
    Times queue;
    situation("queue behind a hilltop", s, 9, [&](const Scene& r) { queue.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    queue.check("queue behind a hilltop", 3, 2.4f);
    s.actors = {car(70, kmh(90), between(3, 60, -6))};
    Times lead;
    situation("lead brakes in a dip", s, 11, [&](const Scene& r) { lead.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    lead.check("lead brakes in a dip", 3, 2.4f);
    // Two cars far ahead melt into one box, which looks like one car that is suddenly nearer.
    s.actors = {car(60, kmh(90))};
    s.edit = [=](LiveState& q, float t) {
        unsure(q);
        if (t > 4 && t < 4.8f) for (Track& o : q.tracks) { o.x -= 20 * (t - 4) + 8; o.vx -= 20; }
    };
    silent("box jumps to another car", s, 10);
}

/// A closing speed that is hardly known is no reason to startle the driver; a well known one is.
void uncertainSpeed() {
    Scene s;
    s.speed = kmh(90);
    s.actors = {car(45, kmh(90))};
    const auto measured = [](float vx, float sigma) {        // for 2 s after 5 s
        return [=](LiveState& q, float t) {
            for (Track& o : q.tracks) { o.sigma_vx = sigma; if (t > 5 && t < 7) o.vx = vx; }
        };
    };
    s.edit = measured(-17, 6);
    silent("box grows in the dark", s, 10);
    s.edit = measured(-17, 1);
    situation("the same, surely measured", s, 10, [](const Scene& r) { CHECK(only(r, CLOSING, 1, 2)); });
    // As well as the tracker usually knows it, a real danger is told as early as ever.
    s = Scene();
    s.speed = kmh(100);
    s.actors = {car(300, 0)};
    s.actors[0].appears = 6;
    s.edit = [](LiveState& q, float) { for (Track& o : q.tracks) o.sigma_vx = 0.6f + 0.02f * o.x; };
    Times jam;
    situation("standing traffic, usual uncertainty", s, 12, [&](const Scene& r) { jam.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    jam.check("usual uncertainty", 3.2f, 2.4f);
}

void persons() {
    Scene s;
    s.speed = kmh(50);
    s.actors = {car(110, 0)};
    s.actors[0].cls = ObjClass::PERSON;
    // 24 Somebody stands in our lane.
    Times person;
    situation("person in the lane", s, 9, [&](const Scene& r) { person.add(r, PERSON); CHECK(only(r, PERSON, 1, 2)); });
    person.check("person at 50 km/h", 2.2f, 1.4f);
    // 25 Steps out between parked cars.
    s.speed = kmh(30);
    s.actors[0].gap = 70; s.actors[0].appears = 4.2f;
    s.actors[0].y = glide(5, 6.5f, 3, 0.3f);
    situation("person steps out", s, 9, [](const Scene& r) { CHECK(r.contact - r.first(PERSON, CRITICAL) > 0.8f); CHECK(only(r, PERSON, 1, 2)); });
    // 26 On the pavement, or across and gone long before us.
    s.actors[0].appears = 0;
    s.actors[0].y = always(3.2f);
    silent("person on the pavement", s, 9);
    s.actors[0].gap = 110;
    s.actors[0].y = glide(2, 8, 5, -5);
    silent("person crosses far ahead", s, 11);
    // 27 On a country road, seen from 60 m; beside it nobody has to be warned.
    for (const float v : {72.0f, 80.0f, 100.0f}) {
        s.speed = kmh(v);
        s.actors[0].gap = 6 * kmh(v);
        s.actors[0].appears = 6 - 60 / kmh(v);
        s.actors[0].y = always(0);
        Times fast;
        situation("person on a country road", s, 9, [&](const Scene& r) { fast.add(r, PERSON); CHECK(only(r, PERSON, 1, 2)); });
        fast.check("person seen from 60 m", 1.2f, 0.9f);
        s.actors[0].appears = 0;
        s.actors[0].y = always(2.4f);
        silent("person beside a country road", s, 9);
        s.curvature = always(1 / 500.0f);
        s.actors[0].y = always(s.curvature(0) * 0.5f * 40 * 40);              // stands in front of us for a moment
        s.actors[0].path = [](float, float gap) { return gap > 30 && gap < 50; };
        silent("person beside a bend", s, 9);
        s.actors[0].path = nullptr;
        s.curvature = always(0);
    }
    // On a motorway every tenth of a second counts: a clear person is known after 0.4 s then, and right in front of us one more look is enough.
    s.speed = kmh(130);
    s.actors[0].gap = 6 * kmh(130);
    s.actors[0].appears = 6 - 60 / kmh(130);
    s.actors[0].y = always(0.3f);
    const auto early = [](LiveState& q) { for (Track& o : q.tracks) o.reliable = o.age > 0.35f && o.unseen < 0.35f; };
    s.edit = [=](LiveState& q, float) { early(q); };
    Times motorway;
    situation("person on a motorway", s, 9, [&](const Scene& r) { motorway.add(r, PERSON); CHECK(only(r, PERSON, 1, 2)); });
    motorway.check("person at 130 km/h", 1.2f, 0.7f);
    // Nobody runs towards us: his speed is only measured wrong.
    s.edit = [=](LiveState& q, float) { early(q); for (Track& o : q.tracks) o.vx -= 3.5f; };
    Times wrong;
    situation("person, speed 13 km/h wrong", s, 9, [&](const Scene& r) { wrong.add(r, PERSON); CHECK(only(r, PERSON, 1, 2)); });
    wrong.check("speed 13 km/h wrong", 1.2f, 0.7f);
    // Most mistakes of the network have low scores. Beside the road and in a bend there is no reason either.
    s.edit = [=](LiveState& q, float) { early(q); for (Track& o : q.tracks) o.score = 0.4f; };
    silent("doubtful person at 130 km/h", s, 9);
    s.edit = [=](LiveState& q, float) { early(q); };
    s.actors[0].y = always(2.4f);
    silent("person beside a motorway", s, 9);
    s.curvature = always(1 / 800.0f);
    s.actors[0].y = always(s.curvature(0) * 0.5f * 40 * 40);
    s.actors[0].path = [](float, float gap) { return gap > 30 && gap < 50; };
    silent("person beside a bend of a motorway", s, 9);
    s.actors[0].path = nullptr;
    s.curvature = always(0);
    // The same for a cyclist on a country road.
    s.speed = kmh(100);
    s.actors[0].cls = ObjClass::BICYCLE;
    s.actors[0].speed = kmh(18);
    s.actors[0].gap = 6 * kmh(82);
    s.actors[0].appears = 6 - 50 / kmh(82);
    s.actors[0].y = always(0.3f);
    Times cyclist;
    situation("cyclist on a country road", s, 9, [&](const Scene& r) { cyclist.add(r, CLOSING); CHECK(only(r, CLOSING, 1, 2)); });
    cyclist.check("cyclist seen from 50 m", 1.85f, 1.0f);
    // Riding ahead of us as fast as we drive there is no reason.
    s.actors[0].speed = kmh(100);
    s.actors[0].gap = kmh(100);
    s.actors[0].appears = 0;
    silent("cyclist as fast as we are", s, 20);
    // The short time is only for people and cyclists right in front of us: in our path for 0.35 s, once near, once further away.
    s.speed = kmh(130);
    s.actors[0] = car(6 * kmh(130), 0);
    s.actors[0].appears = 3;
    s.actors[0].y = always(0.3f);
    s.actors[0].path = [](float, float gap) { return gap > 30 && gap < 30 + 0.35f * kmh(130); };
    silent("car in our path for a moment", s, 5.5f);
    s.actors[0].cls = ObjClass::PERSON;
    int warned = 0;
    situation("person in our path for a moment", s, 5.5f, [&](const Scene& r) { warned += r.count(PERSON) > 0; });
    CHECK(warned > kSeeds / 2);
    s.actors[0].path = [](float, float gap) { return gap > 62 && gap < 62 + 0.35f * kmh(130); };
    silent("person further away in our path for a moment", s, 4.6f);
    s.actors[0].path = nullptr;
    // A score of 0.5 is enough at every speed, in town a lower one as well.
    s.actors[0].appears = 6 - 60 / kmh(130);
    s.edit = [=](LiveState& q, float) { early(q); for (Track& o : q.tracks) o.score = 0.5f; };
    situation("person with score 0.5 at 130 km/h", s, 9, [](const Scene& r) { CHECK(only(r, PERSON, 1, 2)); });
    s.actors[0] = car(110, 0);
    s.actors[0].cls = ObjClass::PERSON;
    s.speed = kmh(50);
    s.edit = [](LiveState& q, float) { for (Track& o : q.tracks) o.score = 0.4f; };
    Times faint;
    situation("doubtful person in town", s, 9, [&](const Scene& r) { faint.add(r, PERSON); CHECK(only(r, PERSON, 1, 2)); });
    faint.check("doubtful person at 50 km/h", 2.2f, 1.4f);
    s.edit = [](LiveState&, float) {};
    s.actors[0].gap = 110;
    s.settings.person = false;
    silent("person switched off", s, 9);
}

void tooClose() {
    Scene s;
    s.speed = kmh(120);
    s.actors = {car(0.65f * kmh(120), kmh(120))};
    // 28 Tailgating: one alert, however long it lasts.
    situation("0.65 s behind at 120 km/h", s, 60, [](const Scene& r) {
        CHECK(only(r, CLOSE, 1, 1));
        CHECK(r.first(CLOSE) > 2 && r.first(CLOSE) < 9);
        CHECK(r.last(CLOSE) > 58);
    });
    s.settings.too_close = false;
    silent("too close switched off", s, 20);
    s.settings.too_close = true;
    s.actors[0].gap = 1.15f * kmh(120);
    silent("1.15 s behind", s, 120);
    s.speed = kmh(36);
    s.actors = {car(0.7f * kmh(36), kmh(36))};
    silent("0.7 s behind at 36 km/h", s, 60);
    // 29 Somebody cuts in, we make room.
    s.speed = kmh(110);
    s.actors = {car(16, kmh(112), always(0), glide(2, 4, -3.5f, 0))};
    s.driver = [](const Scene& r) { return r.t > 4 && r.t < 7 ? -1.0f : 0.0f; };
    silent("cut in, driver opens the gap", s, 20);
    // The same without hurry: nobody has to be told what he is doing already.
    s.actors = {car(18, kmh(110), always(0), glide(2, 4, -3.5f, 0))};
    s.driver = [](const Scene& r) { return r.t > 4.3f && r.t < 9 ? -0.5f : 0.0f; };
    silent("cut in, driver opens the gap slowly", s, 20);
}

void speeding() {
    Scene s;
    s.speed = kmh(112);
    s.edit = [](LiveState& q, float) { q.limit.kmh = 100; q.limit.confidence = 0.9f; q.limit.source = SignSource::CAMERA; };
    // 30 Once, and again after a minute.
    situation("12 km/h too fast", s, 100, [](const Scene& r) {
        CHECK(only(r, SPEEDING, 2, 2));
        CHECK(r.begins[0].t > 5 && r.begins[0].t < 8);
        CHECK(r.begins.size() == 2 && r.begins[1].t - r.begins[0].t > 59.5f && r.begins[1].t - r.begins[0].t < 63);
    });
    s.speed = kmh(104);
    silent("within the margin", s, 100);
    // 31 A new limit is a new reason; a minute has not passed.
    s.speed = kmh(112);
    s.edit = [](LiveState& q, float t) { q.limit.kmh = t < 20 ? 100 : t < 40 ? 80 : 100; q.limit.confidence = 0.9f; };
    situation("limit changes", s, 60, [](const Scene& r) { CHECK(only(r, SPEEDING, 2, 2)); });
    // Tailgating is more urgent. The speed is said when the other car has gone, not a minute later.
    s.edit = [](LiveState& q, float t) { q.limit.kmh = t > 5 ? 100 : 0; q.limit.confidence = 0.9f; };
    s.speed = kmh(130);
    s.actors = {car(0.7f * kmh(130), kmh(130))};
    s.actors[0].leaves = 16;
    situation("too fast behind another car", s, 40, [](const Scene& r) {
        CHECK(r.count(CLOSE) == 1 && r.count(SPEEDING) == 1 && r.begins.size() == 2);
        CHECK(r.first(SPEEDING) > 16 && r.first(SPEEDING) < 19);
        CHECK(r.last(SPEEDING) - r.first(SPEEDING) > 3.5f);
    });
    s.actors.clear();
    // 32 Slowing down behind the sign is the right answer.
    s.speed = kmh(100);
    s.edit = [](LiveState& q, float t) { q.limit.kmh = t < 5 ? 100 : 70; q.limit.confidence = 0.9f; };
    s.driver = [](const Scene& r) { return r.t > 6 && r.own > kmh(70) ? -1.2f : 0.0f; };
    silent("driver slows down behind the sign", s, 30);
    s.driver = [](const Scene&) { return 0.0f; };
    // 33 No limit, only when wet, not sure, own speed unknown, switched off.
    s.speed = kmh(200);
    s.edit = [](LiveState& q, float) { q.limit.kmh = -1; q.limit.confidence = 1; };
    silent("no limit", s, 30);
    s.edit = [](LiveState& q, float) { q.limit.kmh = 80; q.limit.confidence = 1; q.limit.wet_only = true; };
    silent("only when wet", s, 30);
    s.edit = [](LiveState& q, float) { q.limit.kmh = 80; q.limit.confidence = 0.3f; };
    silent("limit not sure", s, 30);
    s.edit = [](LiveState& q, float) { q.limit.kmh = 80; q.limit.confidence = 1; q.ego.speed_sigma = kInf; };
    silent("own speed unknown", s, 30);
    s.edit = [](LiveState& q, float) { q.limit.kmh = 80; q.limit.confidence = 1; };
    s.settings.speeding = false;
    silent("speeding switched off", s, 30);
}

/// Lane borders for a car that moves sideways; `y` = own position in the lane.
auto swaying(Script y) {
    return [=, random = std::mt19937(3), error = Wander()](LiveState& q, float t) mutable {
        float at = y(t);
        at -= 3.5f * std::round(at / 3.5f);               // behind the line it is the next lane
        const float e = error.next(0.03f, 0.5f, 0.1f, random);
        q.lanes.left.c0 = -1.75f - at + e;
        q.lanes.right.c0 = 1.75f - at + e;
        const float sideways = (y(t + 0.05f) - y(t - 0.05f)) / 0.1f;
        q.lanes.left.c1 = q.lanes.right.c1 = -sideways / std::max(5.0f, q.ego.speed);
    };
}

void laneDrift() {
    Scene s;
    s.speed = kmh(100);
    s.settings.lane_drift = true;
    // 34 Slowly over the line and back.
    s.edit = swaying([](float t) { return t < 5 ? 0.0f : t < 10 ? 0.22f * (t - 5) : t < 12 ? 1.1f - 0.5f * (t - 10) : 0.0f; });
    situation("drifting", s, 20, [](const Scene& r) { CHECK(only(r, DRIFT, 1, 1)); CHECK(r.first(DRIFT) > 7.5f && r.first(DRIFT) < 10); });
    s.settings.lane_drift = false;
    silent("lane drift is off by default", s, 20);
    CHECK(!WarningSettings().lane_drift);
    s.settings.lane_drift = true;
    // 35 Changing lanes on purpose, both ways.
    s.edit = swaying(glide(5, 9.5f, 0, 3.5f));
    silent("lane change to the right", s, 20);
    s.edit = swaying(glide(5, 10, 0, -3.5f));
    silent("lane change to the left", s, 20);
    // It begins hesitantly, as real drivers do: 0.4 m/s at the line.
    s.edit = swaying([](float t) { const float u = std::max(0.0f, t - 5); return u < 4 ? 0.05f * u * u : u < 7 ? 0.8f + 0.4f * (u - 4) + 0.15f * (u - 4) * (u - 4) : 3.5f; });
    silent("hesitant lane change", s, 11.5f);
    // 36 Swaying within the lane, and drifting in town.
    s.edit = swaying([](float t) { return 0.45f * std::sin(t / 2.5f); });
    silent("swaying in the lane", s, 120);
    s.speed = kmh(50);
    s.edit = swaying([](float t) { return t < 5 ? 0.0f : std::min(1.1f, 0.22f * (t - 5)); });
    silent("drifting at 50 km/h", s, 20);
}

void leadMoved() {
    Scene s;
    s.speed = 0;
    s.actors = {car(5, 0, between(8, 13, 1.5f))};
    // 37 The light is green, we sleep.
    situation("queue moves on", s, 30, [](const Scene& r) {
        CHECK(only(r, MOVED, 1, 1));
        CHECK(r.first(MOVED) > 10 && r.first(MOVED) < 11.8f);             // 4 m gone after 2.3 s
        CHECK(r.last(MOVED) < 17);
    });
    // 38 We follow normally.
    s.driver = [](const Scene& r) { return r.t > 9.5f && r.own < 8 ? 1.4f : 0.0f; };
    silent("we follow", s, 20);
    s.driver = [](const Scene&) { return 0.0f; };
    // 39 It only closes up a little, or stood for a moment only, or we cannot know our speed.
    s.actors = {car(5, 0, [](float t) { return t > 8 && t < 9 ? 1.5f : t > 9 && t < 10 ? -1.5f : 0.0f; })};
    silent("lead creeps forward", s, 30);
    s.actors = {car(5, 0, between(1.5f, 8, 1.5f))};
    silent("short stop", s, 20);
    s.actors = {car(5, 0, between(8, 13, 1.5f))};
    s.edit = [](LiveState& q, float) { q.ego.speed_sigma = kInf; };
    silent("standing, but speed unknown", s, 20);
    s.edit = [](LiveState&, float) {};
    s.settings.lead_moved = false;
    silent("lead moved switched off", s, 20);
}

void limitedView() {
    Scene s;
    s.edit = [](LiveState& q, float t) { if (t > 3 && t < 20) q.view = {Sight::BLIND, SightReason::GLARE}; };
    // 40 Blind for a while.
    situation("camera blind", s, 30, [](const Scene& r) {
        CHECK(only(r, VIEW, 1, 1));
        NEAR(r.first(VIEW), 8, 0.3);
        NEAR(r.last(VIEW), 21, 0.3);
    });
    s.edit = [](LiveState& q, float t) { if (std::fmod(t, 8) < 3) q.view.sight = Sight::BLIND; else q.view.sight = Sight::REDUCED; };
    silent("short tunnels and reduced sight", s, 60);
}

/// The most urgent alert is shown, and a number that was shown never returns.
void priorities() {
    Scene s;
    s.speed = kmh(112);
    s.edit = [](LiveState& q, float) { q.limit.kmh = 100; q.limit.confidence = 0.9f; };
    s.actors = {car(0.7f * kmh(112), kmh(112), between(20, 23, -5))};
    s.driver = [](const Scene& r) { return r.t > 21.2f && r.t < 25 ? -5.5f : 0.0f; };
    situation("everything at once", s, 40, [](const Scene& r) {
        CHECK(r.count(CLOSE) == 1 && r.count(CLOSING) >= 1 && r.count(SPEEDING) <= 1);
        const float at = r.first(CLOSING);
        for (const Shown& a : r.all) if (a.t >= at && a.t < at + 0.7f) CHECK(a.kind == CLOSING);
    });
    ++situations;
    Warner w;
    LiveState q;
    q.pose.valid = true;
    uint32_t last = 0;
    std::vector<AlertKind> order;
    for (int i = 0; i < 900; ++i) {
        q.t = 5 + i / 30.0;
        q.ego.speed = 30; q.ego.speed_sigma = 0.1f;
        q.view.sight = i > 60 ? Sight::BLIND : Sight::GOOD;              // the lowest one, going on
        q.limit.kmh = i > 300 ? 80 : 0;                                  // a more urgent one for 4 s
        q.limit.confidence = 1;
        w.update(q);
        CHECK(q.alert.serial >= last);
        if (q.alert.serial != last || order.empty() || order.back() != q.alert.kind) order.push_back(q.alert.kind);
        last = q.alert.serial;
    }
    CHECK(last == 2);                                                    // the view alert came back without a new number
    CHECK((order == std::vector<AlertKind>{AlertKind::NONE, VIEW, SPEEDING, VIEW}));
}

/// The same drive must give the same alerts however often the display asks.
void displayRateDoesNotMatter() {
    ++situations;
    Scene s;
    s.speed = kmh(120);
    s.actors = {car(0.7f * kmh(120), kmh(120), between(12, 20, -4))};
    std::vector<float> first, critical;
    for (float rate : {10.0f, 30.0f, 60.0f, 144.0f}) {
        Scene r = s;
        r.display_rate = rate;
        r.run(18);
        CHECK(r.count(CLOSE) == 1);
        CHECK(r.count(CLOSING, CRITICAL) == 1);
        first.push_back(r.first(CLOSE));
        critical.push_back(r.first(CLOSING, CRITICAL));
    }
    for (size_t i = 1; i < first.size(); ++i) { NEAR(first[i], first[0], 0.15); NEAR(critical[i], critical[0], 0.15); }
}

void strangeInput() {
    ++situations;
    Warner w;
    LiveState q;
    const float bad = std::nanf("");
    q.t = std::nan("");
    w.update(q);
    CHECK(q.alert.kind == AlertKind::NONE);
    for (int i = 0; i < 400; ++i) {
        q = LiveState();
        q.t = 10 + i * 0.05;
        q.pose.valid = true;
        q.ego = {q.t, bad, 0.1f, bad, bad, bad, bad, bad};
        q.lanes.curvature = bad;
        q.lanes.left.c0 = bad; q.lanes.left.confidence = 1; q.lanes.valid = true;
        q.limit.kmh = 50; q.limit.confidence = bad;
        Track o;
        o.id = 1; o.x = bad; o.vx = bad; o.y = bad; o.ax = bad; o.in_path = o.reliable = true;
        q.tracks = {o};
        q.lead_id = 1;
        w.update(q);
        CHECK(q.alert.kind == AlertKind::NONE);
    }
    // The clock jumps: evidence from before does not count, and nothing is stuck.
    auto blind = [&](double t) { q = LiveState(); q.t = t; q.view.sight = Sight::BLIND; w.update(q); return q.alert; };
    for (int i = 0; i < 45; ++i) CHECK(blind(1e6 + i * 0.1).kind == AlertKind::NONE);
    CHECK(blind(5).kind == AlertKind::NONE);
    int n = 0;
    while (blind(5 + 0.1 * ++n).kind == AlertKind::NONE && n < 100) {}
    NEAR(0.1 * n, 5, 0.21);
    const uint32_t serial = q.alert.serial;
    CHECK(blind(5 + 0.1 * n).serial == serial && serial == 1);           // same moment again: nothing new
    // A second screen asks late, with an older state in which the car ahead was not seen yet.
    double seen_at[2] = {};
    for (const bool late : {false, true}) {
        Warner v;
        for (int i = 0; i < 40; ++i) {
            q = LiveState();
            q.t = 100 + i * 0.05;
            q.pose.valid = true;
            q.ego.speed = 20; q.ego.speed_sigma = 0.2f;
            Track o;
            o.id = 1; o.x = 30 - 20 * 0.05f * static_cast<float>(i); o.vx = -20; o.age = 2; o.reliable = o.in_path = true;
            q.tracks = {o};
            q.lead_id = 1;
            v.update(q);
            const Alert shown = q.alert;
            if (seen_at[late] == 0 && shown.level == CRITICAL) seen_at[late] = q.t;
            if (!late) continue;
            for (int back : {4, 3, 2, 1}) {
                q.t = 100 + i * 0.05 - 0.01 * back;
                q.tracks.clear();
                q.lead_id = 0;
                v.update(q);
                CHECK(q.alert.kind == shown.kind && q.alert.level == shown.level && q.alert.serial == shown.serial);
            }
        }
    }
    CHECK(seen_at[0] > 100);
    NEAR(seen_at[1], seen_at[0], 1e-9);
    // reset() ends the alert, but the numbers go on.
    w.reset();
    CHECK(blind(5).kind == AlertKind::NONE && q.alert.serial == serial);
    for (int i = 1; i < 60; ++i) blind(5 + i * 0.1);
    CHECK(q.alert.kind == VIEW && q.alert.serial == serial + 1);
}

/// Hours of ordinary traffic with changing leaders, gaps and speeds.
void ordinaryTraffic() {
    ++situations;
    std::mt19937 random(11);
    auto pick = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(random); };
    int false_alarms = 0, contacts = 0;
    const int drives = 240;
    const float seconds = 60;
    for (int n = 0; n < drives; ++n) {
        Scene s;
        const float v = kmh(pick(30, 130)), gap = pick(1.2f, 2.4f);
        s.speed = v;
        s.seed = static_cast<uint32_t>(n);
        const float w1 = pick(3, 9), a1 = pick(0, 1.1f), stop = pick(0, 1) < 0.4f ? pick(15, 40) : 1e9f, brake = pick(1.5f, 2.6f);
        s.actors = {car(3 + gap * v, v, [=](float t) { return t > stop ? -brake : a1 * std::sin(t / w1); })};
        // Neighbours in the next lanes and oncoming traffic.
        s.actors.push_back(car(pick(5, 60), v * pick(0.9f, 1.15f), always(0), always(-3.5f)));
        s.actors.push_back(car(pick(20, 80), v * pick(0.8f, 1.1f), always(0), always(3.5f)));
        s.actors.push_back(car(pick(200, 400), -v, always(0), always(-3.7f)));
        s.driver = follows(gap);
        s.settings.lead_moved = false;
        s.settings.lane_drift = true;
        s.latency = n % 3 ? 0.05f : 0.4f;                    // every third phone is slow
        s.run(seconds);
        for (const Shown& b : s.begins) { ++false_alarms; std::printf("  ordinary traffic %d: %.1f s kind %d level %d\n", n, b.t, static_cast<int>(b.kind), static_cast<int>(b.level)); }
        contacts += s.contact < 1e8f;
    }
    const float hours = drives * seconds / 3600;
    std::printf("ordinary traffic: %d alerts in %.1f h\n", false_alarms, hours);
    CHECK(contacts == 0);
    CHECK(static_cast<float>(false_alarms) / hours < 1);
}

} // namespace

int main() {
    brakingFormula();
    closingIn();
    brakesAgain();
    refuted();
    lateResults();
    closingInStaysSilent();
    onlyTimeToContact();
    uncertainSpeed();
    persons();
    tooClose();
    speeding();
    laneDrift();
    leadMoved();
    limitedView();
    priorities();
    displayRateDoesNotMatter();
    strangeInput();
    ordinaryTraffic();
    std::printf("%d situations\n", situations);
    return REPORT();
}
