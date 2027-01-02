/// What drivers do besides driving there and back: they ask too early, turn round first, change their mind, take a break, let the engine run.
#include "check.hpp"
#include "offroad/ways.hpp"
#include <cstdio>
#include <filesystem>
#include <string>

using namespace ways;

namespace {

const char* kFile = "test_way_driver.way";

bool arrow(const WayGuide& g) { return g.state == WayState::ON_WAY || g.state == WayState::BESIDE; }
/// How far the arrow is from the direction to a place [deg].
double wrong(Rig& r, const WayGuide& g, double north, double east) {
    return std::fabs(wrap(static_cast<double>(g.arrow) - wrap(std::atan2(east - r.car.east, north - r.car.north) - r.car.heading))) / kDegree;
}
Line straight(Rig& r, double north, double east) { return corners({{r.car.north, r.car.east}, {r.car.north + north, r.car.east + east}}); }
/// The app is closed and opened again.
void again(Rig& r, bool same_drive) {
    r.way.close(true);
    r.way.~WayMemory();
    new (&r.way) WayMemory();
    CHECK(r.way.open(kFile, same_drive));
}

void tooEarly() {
    std::printf("-- \"way back\" before there is one\n");
    for (const double before : {0.0, 10.0}) {
        Rig r(3);
        r.car.heading = 0;
        r.stand(5);
        if (before > 0) r.follow(straight(r, before, 0), 4);
        r.way.goBack(true);
        CHECK(r.way.guide(r.pose()).state == WayState::EMPTY);
        r.follow(straight(r, 200, 0), 4);
        const WayGuide g = r.way.guide(r.pose());
        std::printf("asked after %.0f m, 200 m later: recorded %.0f m, arrow %s\n", before, r.way.length(), arrow(g) ? "shown" : "MISSING");
        CHECK(r.way.goingBack() && arrow(g) && wrong(r, g, 0, 0) < 30);
        NEAR(static_cast<double>(g.left), 200 + before, 30);
        r.turnRound();
        ByArrow b;
        CHECK(b.drive(r, 4, 400));
    }
    Rig r(4);                                       // and who takes it back goes on as if nothing had been
    r.stand(5);
    r.way.goBack(true);
    r.follow(straight(r, 12, 0), 4);
    r.way.goBack(false);
    r.follow(straight(r, 100, 0), 4);
    NEAR(r.way.length(), 110, 12);
    CHECK(r.way.guide(r.pose()).state == WayState::FORWARD);
}

/// A half circle first, then the question: nobody wants to be led back round his own turn.
void halfCircles() {
    std::printf("-- turned round in a half circle, and only then \"way back\"\n");
    for (const double radius : {6.0, 8.0, 12.0, 20.0}) {
        Spread off;
        double longest = 0;
        for (unsigned seed = 1; seed <= 12; ++seed) {
            Rig r(seed);
            r.car.heading = 0;
            r.stand(3);
            r.follow(straight(r, 300, 0), 5);
            const double side = seed % 2 ? 1 : -1, v = 3;
            for (double turned = 0; turned < kPi - 0.05;) { const double h = r.car.heading; r.step(v, side * v / radius); turned += std::fabs(wrap(r.car.heading - h)); }
            r.stand(2);
            r.way.goBack(true);
            double bad = 0;
            ByArrow b;
            CHECK(b.drive(r, 3.5, 450, [&](const WayGuide& g) {
                if (!arrow(g) || r.car.north < 60) return;
                const double ahead = std::max(12.0, std::fabs(r.car.east) + 3), e = wrong(r, g, r.car.north - std::sqrt(sq(ahead) - sq(r.car.east)), 0);
                off.add(e);
                bad += e > 60 ? 0.1 : 0;
            }));
            longest = std::max(longest, bad);
        }
        std::printf("radius %2.0f m: arrow off by %.0f deg in 98 %%, more than 60 deg for at most %.1f s\n", radius, off.at(.98), longest);
        CHECK(longest < 2.5);
    }
    {   // Not asked after the turn but 60 m farther on: between two legs of a serpentine lies a slope, and the way round the bend is the right one.
        Rig r(2);
        r.car.heading = 0;
        r.stand(3);
        r.follow(corners({{0, 0}, {200, 0}, {212, 10}, {200, 20}, {130, 20}}), 4);
        r.stand(1);
        r.way.goBack(true);
        const WayGuide g = r.way.guide(r.pose());
        std::printf("serpentine: left %.0f m, arrow %.0f deg\n", static_cast<double>(g.left), static_cast<double>(g.arrow) / kDegree);
        CHECK(g.state == WayState::ON_WAY && std::fabs(static_cast<double>(g.arrow)) > 150 * kDegree && g.left > 270);
    }
    {   // And not before the turn either.
        Rig r(2);
        r.car.heading = 0;
        r.stand(3);
        r.follow(straight(r, 200, 0), 4);
        r.stand(1);
        r.way.goBack(true);
        NEAR(static_cast<double>(r.way.guide(r.pose()).left), 200, 12);
    }
}

void anotherWay() {
    std::printf("-- on the way back the driver takes another way, far from the recorded one\n");
    Rig r(5);
    r.car.heading = 0;
    r.stand(3);
    r.follow(straight(r, 400, 0), 5);
    r.turnRound();
    r.way.goBack(true);
    r.follow(straight(r, -200, 0), 5);
    const size_t points = r.way.line()->points.size();
    r.follow(corners({{r.car.north, 0}, {200, 250}, {350, 500}}), 5);
    const WayGuide g = r.way.guide(r.pose());
    const double driven = 250 + std::hypot(150, 250);
    std::printf("%zu points more, arrow %.0f deg, %.0f m to go\n", r.way.line()->points.size() - points, static_cast<double>(g.arrow) / kDegree, static_cast<double>(g.left));
    CHECK(r.way.line()->points.size() > points + 200);
    CHECK(arrow(g) && wrong(r, g, 300, 417) < 30);              // back where he came from, not across country to the nearest place
    NEAR(static_cast<double>(g.left), 200 + driven, 40);
    r.recording = true;                             // what is true now
    r.out = Truth();
    for (const auto& l : {corners({{0, 0}, {200, 0}, {200, 250}, {350, 500}})}) for (const auto& p : l) r.out.add(p[0], p[1]);
    r.turnRound();
    ByArrow b;
    b.sees = true;
    CHECK(b.drive(r, 5, 1.3 * driven + 300));
    // A few metres beside the way are no other way.
    Rig s(6);
    s.car.heading = 0;
    s.stand(3);
    s.follow(straight(s, 300, 0), 5);
    s.turnRound();
    s.way.goBack(true);
    const size_t before = s.way.line()->points.size();
    s.follow(corners({{s.car.north, 0}, {250, 15}, {100, 15}, {60, 0}}), 4);
    CHECK(s.way.line()->points.size() == before);
}

void engineRuns() {
    std::printf("-- an hour with a running engine: the phone trembles, so the car does not count as standing\n");
    for (const double wander : {2.5, 6.0}) {
        Rig r(7);
        r.stand(5);
        r.follow(winding(300, 7), 4);
        r.stand(3);
        const double before = r.way.length();
        const auto place = std::array<double, 2>{r.car.north, r.car.east};
        r.car.errors.wander = wander;
        r.car.errors.accuracy = 2 * wander;         // as good as the phone says
        r.car.errors.accel = 0.4;
        r.car.errors.gyro = 0.05;
        bool stood = false;
        r.look = [&] { stood = stood || r.tilt.standing(); };
        r.stand(20);
        stood = false;
        r.stand(3580);
        CHECK(!stood);                              // or the test says nothing
        std::printf("GPS wanders by %.1f m: %.0f m became %.0f m\n", wander, before, r.way.length());
        CHECK(r.way.length() < before + 45);
        CHECK(std::hypot(r.car.north - place[0], r.car.east - place[1]) < 1e-9);
    }
    // And one that climbs over rocks more slowly than a walk is no standing car.
    Rig r(8);
    r.car.heading = 0;
    r.stand(5);
    r.follow(straight(r, 100, 0), 4);
    r.follow(straight(r, 80, 0), 0.45);
    std::printf("80 m at 0.45 m/s: recorded %.0f of 180 m\n", r.way.length());
    NEAR(r.way.length(), 180, 15);
}

void breaks() {
    std::printf("-- after a break: where does the way go on?\n");
    std::filesystem::remove(kFile);
    Rig r(9);
    CHECK(r.way.open(kFile));
    r.car.heading = 0;
    r.stand(5);
    r.follow(straight(r, 400, 0), 5);
    r.way.setClimbed(37.5f);

    again(r, false);                                // opened where it was closed: the same way
    CHECK(r.way.climbed() == 37.5f);
    r.stand(3);
    r.follow(straight(r, 60, 0), 5);
    NEAR(r.way.length(), 460, 15);
    CHECK(!r.way.beganAnew());

    r.turnRound();                                  // on the way back, and the app goes down
    r.way.goBack(true);
    r.follow(corners({{r.car.north, r.car.east}, {400, 0}, {260, 0}}), 5);
    again(r, true);
    CHECK(r.way.goingBack());                       // the driver did not take it back
    r.stand(3);
    r.follow(straight(r, -15, 0), 5);               // what the gyroscope had carried is gone too
    WayGuide g = r.way.guide(r.pose());
    std::printf("on the way back: %s, arrow %.0f deg, %.0f m to go\n", arrow(g) ? "goes on" : "FORGOTTEN", static_cast<double>(g.arrow) / kDegree, static_cast<double>(g.left));
    CHECK(arrow(g) && wrong(r, g, 0, 0) < 60);      // 7 m of GPS across, until the car is held against the way again after 30 m
    NEAR(static_cast<double>(g.left), r.car.north, 20);

    r.way.goBack(false);                            // now forwards again, and a break: the next point hangs beside the car and not on the end
    again(r, false);
    CHECK(!r.way.goingBack());
    r.stand(3);
    r.follow(straight(r, 0, 120), 5);
    NEAR(r.way.length(), r.car.north + 120, 30);
    std::printf("another way from there: %.0f m recorded, %.0f m true\n", r.way.length(), r.car.north + 120);

    const auto moved = [&](double north, double east) { r.car.north += north; r.car.east += east; };
    r.way.close(true);                              // carried away: 3 km without the mode
    moved(3000, 0);
    r.way.~WayMemory();
    new (&r.way) WayMemory();
    CHECK(r.way.open(kFile, true));                 // the app had crashed: the same way, with a gap
    r.stand(3);
    r.follow(straight(r, 60, 0), 5);
    CHECK(r.way.length() > 3000 && !r.way.beganAnew());
    r.way.close(true);
    moved(3000, 0);
    r.way.~WayMemory();
    new (&r.way) WayMemory();
    CHECK(r.way.open(kFile, false));                // another drive, somewhere else
    r.stand(3);
    CHECK(r.way.beganAnew() && !r.way.beganAnew());
    const double from = r.car.north;
    r.follow(straight(r, 200, 0), 5);
    std::printf("3 km from the old way: %.0f m recorded after 200 m\n", r.way.length());
    NEAR(r.way.length(), 200, 12);
    r.way.goBack(true);
    CHECK(wrong(r, r.way.guide(r.pose()), from, r.car.east) < 30);
    NEAR(static_cast<double>(r.way.guide(r.pose()).left), 200, 12);

    r.turnRound();                                  // home, and the drive ends there
    ByArrow b;
    r.out = Truth();
    for (double n = from; n < from + 200; n += 1) r.out.add(n, r.car.east);
    CHECK(b.drive(r, 4, 300));
    again(r, false);
    CHECK(!r.way.goingBack());
    r.stand(3);
    r.follow(straight(r, 0, 150), 5);
    std::printf("the next drive from the same start: %.0f m recorded after 150 m\n", r.way.length());
    NEAR(r.way.length(), 150, 12);
    r.way.close(false);
}

} // namespace

int main() {
    tooEarly();
    halfCircles();
    anotherWay();
    engineRuns();
    breaks();
    return REPORT();
}
