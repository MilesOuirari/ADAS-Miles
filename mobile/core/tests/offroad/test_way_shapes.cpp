/// Ways with crossings, rings, forks, dead ends, turning on the spot, leaving and coming back: with GPS alone and with SLAM alone.
#include "check.hpp"
#include "offroad/ways.hpp"
#include <memory>
#include <string>

using namespace ways;

namespace {

struct Drive { double recorded = 0, left = 0, driven = 0, ended = -1, farthest = 0; int unsure = 0, beside = 0, looks = 0; bool there = false; };

double toLine(const Truth& t, double n, double e) { double away; t.nearest(n, e, 0, t.p.size() - 1, away); return away; }

/// Back by the arrow alone. `farthest`: how far the car came away from everything it had driven before.
Drive home(Rig& r, double v) {
    Drive d;
    d.recorded = r.way.length();
    r.way.goBack(true);
    d.left = static_cast<double>(r.way.guide(r.pose()).left);
    const double from = r.car.way;
    ByArrow b;
    d.there = b.drive(r, v, 1.4 * d.left + 80, [&](const WayGuide&) { d.farthest = std::max(d.farthest, toLine(r.out, r.car.north, r.car.east)); });
    d.driven = r.car.way - from;
    d.ended = b.ended; d.unsure = b.unsure; d.beside = b.beside; d.looks = b.looks;
    return d;
}
std::unique_ptr<Rig> rig(unsigned seed, bool slam) {
    auto r = std::make_unique<Rig>(seed);
    if (slam) { r->slam = Drifting(); r->car.gps_on = false; }
    r->stand(5);
    return r;
}
void tell(const char* name, bool slam, const Drive& d) {
    std::printf("%-28s %s: recorded %4.0f m, led back along %4.0f m, %s after %4.0f m, %4.1f m from the start, at most %4.1f m off, unsure %d, beside %d of %d\n", name, slam ? "SLAM" : "GPS ", d.recorded, d.left,
                d.there ? "arrived" : "NOT THERE", d.driven, d.ended, d.farthest, d.unsure, d.beside, d.looks);
}
/// `shortest`: true length of the way back, from the map of the test.
void judge(const char* name, bool slam, const Drive& d, double shortest) {
    tell(name, slam, d);
    CHECK(d.there);
    CHECK(d.ended < 25);
    NEAR(d.left, shortest, 0.05 * shortest + 15);
    CHECK(d.farthest < 15);                         // 2 % and 4 degrees of SLAM after some minutes, two fixes that disagree: as much as that
    CHECK(d.unsure < 0.02 * d.looks);
}

} // namespace

int main() {
    for (const bool slam : {false, true}) for (unsigned seed = 1; seed <= 3; ++seed) {
        const double v = seed == 2 ? 2 : 4;
        {
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {150, 0}, {150, 100}}), v);
            r->turnRound();
            r->follow(corners({{150, 100}, {150, 0}}), v);
            r->follow(corners({{150, 0}, {300, 10}}), v);
            r->turnRound();
            judge("dead end on the way", slam, home(*r, v), 300);
        }
        {
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {250, 0}}), v);
            r->turnRound();
            r->follow(corners({{250, 0}, {120, 0}}), v);
            judge("turned long before asking", slam, home(*r, v), 120);
        }
        {
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {200, 0}, {200, 100}, {100, 100}, {100, -80}}), v);
            r->turnRound();
            judge("ring that crosses itself", slam, home(*r, v), 180);
        }
        {
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {160, 0}, {160, 90}, {0, 90}, {-20, 0}, {160, 0}, {160, 90}}), v);
            r->turnRound();
            judge("twice round a ring", slam, home(*r, v), 250);
        }
        {   // Serpentines 25 m apart: near enough to mix them up, and they must not be cut off.
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {120, 0}, {125, 12}, {120, 25}, {0, 25}, {-5, 37}, {0, 50}, {120, 50}, {160, 90}}), v);
            r->turnRound();
            judge("serpentines", slam, home(*r, v), 3 * 120 + 4 * 13 + 57);
        }
        {   // Back to a fork, then on into the other branch, and home from there: not into the first branch again.
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {150, 0}, {280, 75}}), v);
            r->turnRound();
            r->way.goBack(true);
            r->follow(corners({{280, 75}, {150, 0}}), v);
            CHECK(r->way.guide(r->pose()).state == WayState::ON_WAY);
            r->way.goBack(false);
            CHECK(!r->way.goingBack() && r->way.guide(r->pose()).state == WayState::FORWARD);
            r->follow(corners({{150, 0}, {280, -75}}), v);
            r->turnRound();
            judge("the other branch of a fork", slam, home(*r, v), 300);
        }
        {   // Two turns on the spot in the middle of the way, like a tracked vehicle.
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {120, 0}}), v);
            r->stand(1);
            r->car.spins = true;
            for (int i = 0; i < 4000; ++i) r->step(0, 0.63);
            for (int i = 0; i < 200; ++i) r->step(0, 0);
            r->car.spins = false;
            r->follow(corners({{120, 0}, {220, 60}}), v);
            r->turnRound();
            judge("turning on the spot", slam, home(*r, v), 237);
        }
        {   // Leaves the way for a long bow, comes back to it much nearer to the start.
            auto r = rig(seed, slam);
            r->follow(corners({{0, 0}, {300, 0}}), v);
            r->turnRound();
            r->way.goBack(true);
            r->recording = false;
            int beside = 0;
            double worst = 0;
            r->look = [&] {
                const WayGuide g = r->way.guide(r->pose());
                if (g.state != WayState::BESIDE) return;
                ++beside;
                // The arrow leads to the way: to a place of it, and not away from home.
                const double to = r->car.heading + static_cast<double>(g.arrow);
                if (r->car.east > 20) worst = std::max(worst, std::fabs(wrap(to - std::atan2(-r->car.east, 0))) / kDegree);
            };
            r->follow(corners({{300, 0}, {250, 0}, {220, 40}, {160, 50}, {120, 0}, {100, 0}}), v);
            r->look = {};
            const WayGuide g = r->way.guide(r->pose());
            std::printf("beside the way %d times, arrow to it off by at most %.0f deg, then %s with %.0f m left\n", beside, worst, g.state == WayState::ON_WAY ? "on the way" : "NOT on the way", static_cast<double>(g.left));
            CHECK(beside > 20 && worst < 60);
            CHECK(g.state == WayState::ON_WAY);
            NEAR(g.left, 100, 15);
            CHECK(home(*r, v).there);
        }
    }
    {   // A ring: pressing the button at its end means being there.
        auto r = rig(4, false);
        r->follow(corners({{0, 0}, {200, 0}, {200, 100}, {5, 90}, {2, -5}}), 4);
        r->way.goBack(true);
        const WayGuide g = r->way.guide(r->pose());
        CHECK(g.state == WayState::ARRIVED && g.left < 20);
    }
    return REPORT();
}
