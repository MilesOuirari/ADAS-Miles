/// What happens on a real drive: GPS gone, jumping, not there yet; the app closed and opened again; backwards out of a parking place.
#include "check.hpp"
#include "offroad/ways.hpp"
#include <cstdio>
#include <filesystem>
#include <string>

using namespace ways;

namespace {

double off(Rig& r) {                                ///< Of the place on the map from the true one [m]
    const MapPlace p = r.way.onMap(r.pose());
    if (!p.known) return 1e9;
    double n, e;
    r.car.map().to(p.lat, p.lon, n, e);
    return std::hypot(n - r.car.north, e - r.car.east);
}
double turnedOff(Rig& r) { return std::fabs(wrap(static_cast<double>(r.way.onMap(r.pose()).heading) - r.car.heading)) / kDegree; }
const char* kFile = "test_way_events.way";

} // namespace

int main() {
    std::printf("-- before anything is known\n");
    {
        WayMemory w;
        SlamPose p;
        p.t = 5;
        CHECK(w.guide(p).state == WayState::EMPTY && !w.onMap(p).known && w.line()->points.empty() && w.length() == 0);
        w.add(p);
        w.goBack(true);
        CHECK(w.goingBack() && w.guide(p).state != WayState::ON_WAY);
        w.goBack(false);
        p.t = NAN;
        w.add(p);
        GpsFix f;
        f.t = 6; f.lat = NAN;
        w.gps(f, p);
        CHECK(!w.onMap(p).known);
    }
    std::printf("-- GPS is gone on the way back, for a minute\n");
    for (unsigned seed = 1; seed <= 5; ++seed) {
        Rig r(seed);
        r.stand(5);
        r.follow(winding(500, seed), 4);
        r.turnRound();
        r.way.goBack(true);
        const double t0 = r.car.t;
        double unsure_at = -1, again_at = -1;
        int wrong = 0, shown = 0, flicker = 0;
        WayState last = WayState::ON_WAY;
        ByArrow b;
        b.sees = true;
        b.drive(r, 4, 900, [&](const WayGuide& g) {
            const double t = r.car.t - t0;
            r.car.gps_on = !(t > 20 && t < 80);
            if (t > 20 && t < 80) {
                if (g.state == WayState::UNSURE && unsure_at < 0) unsure_at = t - 20;
                if (unsure_at >= 0) { shown += g.state == WayState::ON_WAY || g.state == WayState::BESIDE; }
            }
            if (t > 24 && t < 80) CHECK(g.estimated);
            if (t > 80 && again_at < 0 && (g.state == WayState::ON_WAY || g.state == WayState::BESIDE)) again_at = t - 80;
            flicker += g.state != last;
            last = g.state;
            wrong += g.state == WayState::ON_WAY && b.arrow.v.size() && b.arrow.v.back() > 60;
        });
        std::printf("unsure %.0f s after the last fix, arrow again %.1f s after the next one, %d changes, %d arrows wrong by more than 60 deg\n", unsure_at, again_at, flicker, wrong);
        CHECK(unsure_at > 3 && unsure_at < 20);
        CHECK(shown == 0 && flicker <= 6 && wrong == 0);
        CHECK(again_at >= 0 && again_at < 5);
        CHECK(b.ended >= 0);
    }
    std::printf("-- GPS was gone while recording: a gap, and the way back leads over it\n");
    {
        Rig r(3);
        r.stand(5);
        r.follow(corners({{0, 0}, {150, 0}}), 4);
        r.car.gps_on = false;
        r.follow(corners({{150, 0}, {250, 60}, {350, 0}}), 4);
        r.car.gps_on = true;
        r.follow(corners({{350, 0}, {500, 0}}), 4);
        int gaps = 0;
        const auto l = r.way.line();
        for (const WayPoint& p : l->points) gaps += p.gap;
        CHECK(gaps == 1);
        r.turnRound();
        r.way.goBack(true);
        ByArrow b;
        const bool there = b.drive(r, 4, 700);
        std::printf("%d gap, %s\n", gaps, there ? "arrived" : "NOT THERE");
        CHECK(there);
    }
    std::printf("-- a reflection: 200 m away for 10 s\n");
    {
        Rig r(5);
        r.stand(5);
        r.follow(winding(200, 5), 4);
        Spread moved;
        const auto keep = r.car.errors;
        for (int i = 0; i < 3000; ++i) {
            const double n = r.car.north, e = r.car.east;
            if (i < 2000) { r.car.north += 200; r.step(4, 0); r.car.north -= 200; } else r.step(4, 0);
            (void)n; (void)e;
            if (i % 20 == 0) moved.add(off(r));
        }
        r.car.errors = keep;
        std::printf("shown place off by %.1f m in the middle, %.1f m at most\n", moved.at(.5), moved.at(1));
        CHECK(moved.at(1) < 15);
    }
    std::printf("-- standing for 10 minutes, then turning on the spot\n");
    {
        Rig r(6);
        r.stand(5);
        r.follow(winding(150, 6), 3);
        r.stand(2);
        const size_t before = r.way.line()->points.size();
        r.stand(600);
        CHECK(r.way.line()->points.size() == before);
        const double stood = turnedOff(r);
        r.car.spins = true;
        for (int i = 0; i < 1000; ++i) r.step(0, 0.6);
        for (int i = 0; i < 100; ++i) r.step(0, 0);
        std::printf("direction off by %.1f deg after standing, %.1f deg after turning\n", stood, turnedOff(r));
        CHECK(stood < 8 && turnedOff(r) < 10);
        CHECK(r.way.line()->points.size() <= before + 2);
    }
    std::printf("-- backwards out of a parking place, then away\n");
    {
        Rig r(7);
        r.stand(3);
        for (int i = 0; i < 2400; ++i) r.step(-1.6, 0.05);
        for (int i = 0; i < 200; ++i) r.step(0, 0);
        r.follow(corners({{r.car.north, r.car.east}, {r.car.north + 60, r.car.east + 10}, {r.car.north + 200, r.car.east}}), 5);
        std::printf("direction off by %.1f deg, place by %.1f m\n", turnedOff(r), off(r));
        CHECK(turnedOff(r) < 8 && off(r) < 10);
        // And once more in the middle: a phone that knows its direction notices that the car goes backwards.
        r.stand(1);
        for (int i = 0; i < 1600; ++i) r.step(-2, 0);
        const double back = turnedOff(r);
        r.stand(1);
        std::printf("driving backwards: direction off by %.1f deg\n", back);
        CHECK(back < 15);
    }
    std::printf("-- backwards out of a parking place, and then slower than 4 m/s: GPS alone takes the tail for the nose\n");
    for (const bool feels : {true, false}) for (const double v : {2.5, 3.5}) for (const double back : {4.0, 9.0}) {
        int wrong = 0, shown = 0, late = 0, looks = 0;
        for (unsigned seed = 1; seed <= 6; ++seed) {
            Rig r(seed);
            r.feels = feels;
            r.stand(5);
            r.follow(corners({{0, 0}, {120, 0}}), 5);
            r.stand(2);
            const double h = r.car.heading;
            r.way.turned();                         // a phone put into its holder again: its direction is that of nobody
            r.stand(2);
            r.way.goBack(true);
            double forward = -1;
            r.look = [&] {
                const WayGuide g = r.way.guide(r.pose());
                const bool arrow = g.state == WayState::ON_WAY || g.state == WayState::BESIDE;
                ++looks;
                shown += arrow;
                late += !arrow && forward >= 0 && r.car.t > forward + 4;
                wrong += arrow && turnedOff(r) > 60;
            };
            for (double t = 0; t < back; t += Car::kStep) r.step(-2, 0);
            r.stand(0.5);
            forward = r.car.t;
            for (double t = 0; t < 25; t += Car::kStep) r.step(v, 0);
            r.look = {};
            (void)h;
        }
        std::printf("%.0f s back, then %.1f m/s, %s: wrong way round in %d of %d looks, arrow in %d, missing later than 4 s after driving off in %d\n", back, v,
                    feels ? "felt by the accelerometer" : "GPS alone               ", wrong, looks, shown, late);
        CHECK(wrong == 0);
        if (feels) CHECK(late == 0 && shown > 0.7 * looks);
    }
    std::printf("-- nothing from the sensors for a while, and the car was turned meanwhile\n");
    for (const double gone : {2.0, 8.0}) {
        Rig r(3);
        r.stand(5);
        r.follow(corners({{0, 0}, {150, 0}}), 4);
        r.stand(2);
        r.car.t += gone;
        r.car.heading = wrap(r.car.heading + 90 * kDegree);
        r.tilt.reset();                             // another zero of the direction
        r.stand(1);
        const double said = static_cast<double>(r.way.onMap(r.pose()).heading_sigma) / kDegree;
        double until = -1;
        const double t0 = r.car.t;
        r.look = [&] { if (until < 0 && turnedOff(r) < 15 && r.way.onMap(r.pose()).heading_sigma < 0.44f) until = r.car.t - t0; };
        for (int i = 0; i < 4000; ++i) r.step(3, 0);
        r.look = {};
        std::printf("%.0f s: direction counts as known to %.0f deg, right again after %.1f s\n", gone, said, until);
        CHECK(said > 25 && until > 0 && until < 8);
    }
    std::printf("-- a phone without gyroscope: the course of GPS alone\n");
    {
        Rig r(8);
        WayMemory w;
        Truth out;
        long n = 0;
        int good = 0, looks = 0;
        const auto drive = [&](const Line& l, bool back) {
            Follower f(l);
            double turn = 0;
            while (f.steer(r.car, 5, turn)) {
                r.car.step(5, turn);
                SlamPose p;
                p.t = r.car.t;
                if (n % 200 == 0) w.gps(r.car.fix(), p);
                if (n % 20 == 10) w.add(p);
                if (back && n % 20 == 10) { ++looks; good += w.guide(p).state == WayState::ON_WAY || w.guide(p).state == WayState::ARRIVED; }
                if (!back && n % 20 == 0) out.add(r.car.north, r.car.east);
                ++n;
            }
        };
        const Line l = winding(300, 8);
        drive(l, false);
        CHECK(w.length() > 250 && w.length() < 380);
        CHECK(w.line()->north_known && std::fabs(w.line()->north) < 1e-3f);
        w.goBack(true);
        r.turnRound();
        Line b(l.rbegin(), l.rend());
        drive(b, true);
        std::printf("arrow in %d of %d looks\n", good, looks);
        CHECK(good > 0.7 * looks);
    }
    std::printf("-- the app is closed on the way and opened again\n");
    {
        std::filesystem::remove(kFile);
        Rig r(9);
        CHECK(r.way.open(kFile));
        r.stand(5);
        r.follow(corners({{0, 0}, {250, 0}}), 4);
        const size_t points = r.way.line()->points.size();
        const double length = r.way.length();
        r.way.~WayMemory();                         // the process dies: nobody calls close()
        new (&r.way) WayMemory();
        CHECK(r.way.open(kFile));
        CHECK(r.way.line()->points.size() == points);
        NEAR(r.way.length(), length, 0.5);
        CHECK(r.way.guide(r.pose()).state == WayState::FORWARD);
        r.follow(corners({{250, 0}, {300, 30}, {420, 30}}), 4);
        NEAR(r.way.length(), 430, 25);
        int gaps = 0;
        const auto l = r.way.line();
        for (const WayPoint& p : l->points) gaps += p.gap;
        CHECK(gaps == 1);
        r.turnRound();
        r.way.goBack(true);
        ByArrow b;
        CHECK(b.drive(r, 4, 600));
        std::printf("-- a new way: the old one is gone, and the file begins again\n");
        r.way.newWay();
        r.way.save();                               // the file waits for whoever may wait for the disk
        CHECK(!r.way.goingBack() && r.way.length() == 0 && r.way.line()->points.empty());
        CHECK(std::filesystem::file_size(kFile) == 40);
        r.recording = true;
        r.out = Truth();
        r.out.add(r.car.north, r.car.east);
        r.follow(corners({{r.car.north, r.car.east}, {r.car.north + 20, r.car.east - 80}, {r.car.north + 20, r.car.east - 200}}), 4);
        NEAR(r.way.length(), 202, 12);
        NEAR(r.way.line()->points[0].x, 0, 0.01);
        r.turnRound();
        r.way.goBack(true);
        ByArrow again;
        CHECK(again.drive(r, 4, 300));
        r.way.close(false);
        CHECK(!std::filesystem::exists(kFile));
    }
    std::printf("-- the phone is turned in its holder on the way back\n");
    {
        Rig r(10);
        r.stand(5);
        r.follow(winding(400, 10), 4);
        r.turnRound();
        r.way.goBack(true);
        double t = 0;
        bool done = false;
        int wrong = 0;
        ByArrow b;
        b.sees = true;
        b.drive(r, 4, 700, [&](const WayGuide& g) {
            t += 0.1;
            if (t > 30 && !done) { done = true; r.car.phone_yaw = 40 * kDegree; r.tilt.reset(); r.way.turned(); }
            wrong += done && g.state == WayState::ON_WAY && b.arrow.v.back() > 60;
        });
        std::printf("arrows wrong by more than 60 deg afterwards: %d\n", wrong);
        CHECK(wrong <= 2 && b.ended >= 0);
    }
    return REPORT();
}
