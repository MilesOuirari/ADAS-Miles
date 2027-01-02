/// The way back with GPS alone: SLAM says OFF all the time. This is what the first version of the app lives from.
#include "check.hpp"
#include "offroad/ways.hpp"

using namespace ways;

namespace {

struct Sum { Spread across, arrow, ended, left, sure; int arrived = 0, drives = 0; double unsure = 0, beside = 0, looks = 0; };

Sum many(bool sees, double wander, double accuracy, unsigned count, bool print = true) {
    Sum s;
    for (unsigned seed = 1; seed <= count; ++seed) {
        Rig r(seed);
        r.car.hills = 8 * kDegree;
        r.car.errors.wander = wander;
        r.car.errors.accuracy = accuracy;
        const double v = seed % 3 == 0 ? 1.5 : seed % 3 == 1 ? 4 : 8;
        r.stand(5);
        r.follow(winding(400, seed), v);
        CHECK(r.way.guide(r.pose()).state == WayState::FORWARD);
        r.turnRound();
        r.way.goBack(true);
        ByArrow b;
        b.sees = sees;
        ++s.drives;
        if (b.drive(r, v, 900)) { ++s.arrived; s.ended.add(b.ended); }
        s.unsure += b.unsure; s.beside += b.beside; s.looks += b.looks;
        for (const double x : b.across.v) s.across.add(x);
        for (const double x : b.arrow.v) s.arrow.add(x);
        for (const double x : b.left.v) s.left.add(x);
        for (const double x : b.sure.v) s.sure.add(x);
    }
    if (print) std::printf("GPS only, wandering %.1f m, accuracy %2.0f m, driver %-22s: arrived %d of %d, across %.1f / %.1f m, arrow %.0f / %.0f / %.0f deg (50 / 90 / 98 %%), left %.0f / %.0f m, unsure %.1f %%, beside %.1f %%, end %.0f m, off by sigmas %.1f\n",
        wander, accuracy, sees ? "sees the old tracks" : "knows only the arrow", s.arrived, s.drives, s.across.at(.5), s.across.at(.9), s.arrow.at(.5), s.arrow.at(.9), s.arrow.at(.98), s.left.at(.5), s.left.at(.9),
        100 * s.unsure / s.looks, 100 * s.beside / s.looks, s.ended.at(.99), s.sure.at(.9));
    return s;
}

} // namespace

int main() {
    for (const bool sees : {true, false}) {
        Sum s = many(sees, 2.5, 5, 24);
        CHECK(s.arrived == s.drives);
        CHECK(s.arrow.at(.9) < 30);
        CHECK(s.across.at(.9) < (sees ? 5 : 7));
        CHECK(s.left.at(.9) < 20);
        CHECK(s.unsure == 0);                           // never while GPS is there
        CHECK(s.ended.at(.99) < 25);
        CHECK(s.sure.at(.9) < 2);
    }
    {
        Sum good = many(true, 1.5, 3, 12), bad = many(true, 6, 12, 12);
        CHECK(good.arrived == good.drives && good.unsure == 0);
        CHECK(bad.arrived == bad.drives && bad.unsure < 0.02 * bad.looks);
    }
    return REPORT();
}
