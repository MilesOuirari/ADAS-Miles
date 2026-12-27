#include "check.hpp"
#include "road/test_lanes_scene.hpp"
#include <limits>

using namespace miles;
using scene::Car;
using scene::Road;
using scene::Stripe;
using scene::kDegree;

namespace {

/// The camera angles of the car as known to the software.
CameraPose known(const Car& car) {
    CameraPose p = car.pose;
    p.progress = 1;
    p.valid = true;
    return p;
}

/// Drives and returns the result of the last picture.
LaneState drive(LaneFinder& finder, Car& car, const Road& road, const CameraPose& pose, int pictures, double dt = 0.1) {
    LaneState out;
    for (int i = 0; i < pictures; ++i) {
        car.move(dt);
        out = finder.update(car.look(road), pose, car.ego());
    }
    return out;
}

bool empty(const LaneState& s) {
    return !s.valid && s.width == 0 && s.left.confidence == 0 && s.right.confidence == 0 && s.left2.confidence == 0 &&
           s.right2.confidence == 0 && s.left.c0 == 0 && s.right.c0 == 0;
}

void straightRoad() {
    Road road = scene::lane(3.6);
    road.stripes.push_back({-1.8 - 3.5, 0.15, 0, 0});
    road.stripes.push_back({1.8 + 3.5, 0.15, 3, 9});
    Car car;
    car.pose.yaw = -0.02f;
    car.pose.roll = 0.015f;
    car.y = 0.4;                                    // 40 cm right of the middle
    LaneFinder finder;
    const LaneState s = drive(finder, car, road, known(car), 25);
    CHECK(s.valid);
    NEAR(s.left.c0, -2.2, 0.06); NEAR(s.right.c0, 1.4, 0.06); NEAR(s.width, 3.6, 0.06);
    NEAR(s.left.at(40), -2.2, 0.35); NEAR(s.right.at(40), 1.4, 0.35);
    NEAR(s.curvature, 0, 4e-4);
    CHECK(s.left.confidence > 0.8f); CHECK(s.right.confidence > 0.8f);
    CHECK(s.left.dashed); CHECK(!s.right.dashed);
    CHECK(s.right.x_begin < 8); CHECK(s.right.x_end > 25);
    CHECK(s.left2.confidence > 0.4f); NEAR(s.left2.c0, -5.7, 0.15); CHECK(!s.left2.dashed);
    CHECK(s.right2.confidence > 0.4f); NEAR(s.right2.c0, 4.9, 0.15); CHECK(s.right2.dashed);

    float u, v, c;
    CHECK(finder.vanishingPoint(u, v, c));
    const RoadView view{car.cam, car.pose, 0};
    float tu, tv;
    CHECK(view.toPixel(1e5f, 0, 0, tu, tv));
    NEAR(u, tu, 2.0); NEAR(v, tv, 2.0); CHECK(c > 0.5f);

    // Drifting 1 degree to the left
    car.heading = -kDegree;
    const LaneState d = drive(finder, car, road, known(car), 10);
    CHECK(d.valid);
    NEAR(d.right.c1, kDegree, 0.004);
    NEAR(d.right.c0, 1.8 - car.y, 0.08);
}

void widthsAndBends() {
    for (double width : {2.75, 3.25, 3.75, 4.1}) {
        Car car;
        LaneFinder finder;
        const LaneState s = drive(finder, car, scene::lane(width), known(car), 20);
        CHECK(s.valid);
        NEAR(s.width, width, 0.07);
    }
    for (double radius : {-1500.0, -500.0, 300.0, 900.0}) {
        const Road road = scene::lane(3.5, 1 / radius);
        Car car;
        car.speed = 20;
        car.follow(road);
        LaneFinder finder;
        const LaneState s = drive(finder, car, road, known(car), 25);
        CHECK(s.valid);
        NEAR(s.left.c0, -1.75, 0.08); NEAR(s.right.c0, 1.75, 0.08);
        NEAR(s.curvature * radius, 1, 0.15);
        NEAR(s.right.at(30), 1.75 + 450 / radius, 0.35);
    }
}

void otherPictures() {
    const Intrinsics cams[] = {{1280, 720, 980, 980, 639.5f, 359.5f}, {480, 360, 380, 380, 239.5f, 179.5f}};
    for (const Intrinsics& cam : cams) {
        Car car;
        car.cam = cam;
        LaneFinder finder;
        const LaneState s = drive(finder, car, scene::lane(3.5), known(car), 15);
        CHECK(s.valid);
        NEAR(s.width, 3.5, 0.1); NEAR(s.left.c0, -1.75, 0.08);
    }
}

void missingBorder() {
    Road road = scene::lane(3.4);
    Car car;
    LaneFinder finder;
    CHECK(drive(finder, car, road, known(car), 15).valid);
    road.stripes = {{-1.7, 0.15, 0, 0}};
    LaneState s = drive(finder, car, road, known(car), 25);
    CHECK(s.valid);
    CHECK(s.left.confidence > 0.6f);
    NEAR(s.right.c0, 1.7, 0.1);
    CHECK(s.right.confidence == 0); CHECK(s.right.x_end == 0);      // calculated: must not look like seen
    NEAR(s.width, 3.4, 0.1);
    s = drive(finder, car, road, known(car), 80);                   // 200 m later the lane may have another width
    CHECK(empty(s));

    // Never seen both borders: the width is unknown, unless the next lane shows it.
    LaneFinder fresh;
    CHECK(empty(drive(fresh, car, road, known(car), 25)));
    road.stripes.push_back({-1.7 - 3.2, 0.15, 3, 9});
    s = drive(fresh, car, road, known(car), 25);
    CHECK(s.valid);
    NEAR(s.width, 3.2, 0.15);
    CHECK(s.right.confidence == 0);
}

/// Where a lane becomes wider the old width must not be continued beside a visible border.
void divergingBorder() {
    struct Case { double slope, wider; };
    for (const Case& c : {Case{0.06, 0.8}, Case{0.1, 1.2}}) {
        Road road = scene::lane(3.5);
        Car car;
        LaneFinder finder;
        CHECK(drive(finder, car, road, known(car), 20).valid);
        const double from = car.x + 10;
        const auto border = [c, from](double s) { return 1.75 + std::clamp(c.slope * (s - from), 0.0, c.wider); };
        road.stripes = {{-1.75, 0.15, 0, 0}};
        road.extra = [border](double s, double n, double g) { return std::fabs(n - border(s)) < 0.09 ? 200.0 : g; };
        int guesses = 0;
        while (car.x < from + 100) {
            const LaneState s = drive(finder, car, road, known(car), 1);
            guesses += s.valid && std::fabs(s.right.c0 - border(car.x)) > 0.4;
        }
        CHECK(guesses <= 4);
    }
}

/// A width seen for some metres only, as at a junction, is not enough to calculate a border.
void shortProof() {
    Road road = scene::lane(3.5);
    Car car;
    car.speed = 8;
    LaneFinder finder;
    for (int i = 0; i < 40 && !drive(finder, car, road, known(car), 1).valid; ++i) {}
    CHECK(drive(finder, car, road, known(car), 5).valid);
    road.stripes.pop_back();
    int guesses = 0;
    for (int i = 0; i < 30; ++i) {
        const LaneState s = drive(finder, car, road, known(car), 1);
        guesses += s.valid && s.right.confidence == 0;
    }
    CHECK(guesses == 0);
}

void staysSilent() {
    Car car;
    LaneFinder finder;
    Road bare;                                      // asphalt without paint
    CHECK(empty(drive(finder, car, bare, known(car), 20)));

    LaneFinder no_pose;                             // grain and noise must not invent a direction
    Car tilted;
    tilted.pose.pitch = static_cast<float>(3 * kDegree);
    float u, v, c;
    for (int i = 0; i < 30; ++i) {
        CHECK(empty(drive(no_pose, tilted, bare, CameraPose(), 1)));
        CHECK(!no_pose.vanishingPoint(u, v, c));
    }

    Road snow = bare;                               // bright patches everywhere
    snow.extra = [](double s, double n, double g) {
        return Car::random(static_cast<int>(std::floor(s / 0.5)), static_cast<int>(std::floor(n / 0.3)) + 1000) > 0.6 ? 220.0 : g;
    };
    LaneFinder in_snow;
    int guesses = 0;
    for (int i = 0; i < 40; ++i) guesses += drive(in_snow, car, snow, known(car), 1).valid;
    CHECK(guesses <= 2);

    Road shade = bare;                              // shadows of a fence across the road
    shade.extra = [](double s, double, double g) { return std::fmod(s, 1.5) < 0.4 ? g : 0.45 * g; };
    LaneFinder in_shade;
    guesses = 0;
    for (int i = 0; i < 40; ++i) guesses += drive(in_shade, car, shade, known(car), 1).valid;
    CHECK(guesses == 0);

    // Turning at a junction: lines seen before mean nothing any more.
    LaneFinder turning;
    car = Car();
    car.speed = 6;
    CHECK(drive(turning, car, scene::lane(), known(car), 20).valid);
    car.turn = 0.35;
    CHECK(empty(drive(turning, car, scene::lane(), known(car), 3)));
    CHECK(!turning.vanishingPoint(u, v, c));

    // Lines end: a remembered line may not live on.
    LaneFinder ending;
    car = Car();
    CHECK(drive(ending, car, scene::lane(), known(car), 20).valid);
    CHECK(empty(drive(ending, car, bare, known(car), 15)));

    LaneFinder half;                                // only the solid one ends, in slow traffic
    car = Car();
    car.speed = 10;
    CHECK(drive(half, car, scene::lane(), known(car), 25).valid);
    Road left_only = scene::lane();
    left_only.stripes.pop_back();
    CHECK(drive(half, car, left_only, known(car), 8).right.confidence == 0);
}

/// In a jam the lines disappear behind vehicles, whose edges move along with the own car.
void jam() {
    Road road = scene::lane(3.2);
    road.stripes[1] = {1.6, 0.15, 4, 12};
    Car car;
    car.speed = 9;
    LaneFinder finder, fresh;
    CHECK(drive(finder, car, road, known(car), 25).valid);
    car.speed = 2;
    road.stripes.clear();
    int guesses = 0;
    const auto creep = [&](LaneFinder& f, int pictures) {
        for (int i = 0; i < pictures; ++i) {
            const double from = car.x;
            road.extra = [from](double s, double n, double g) {
                const bool edge = std::fabs(n + 2.2) < 0.07 || std::fabs(n - 1.7) < 0.07;
                return edge && s > from + 4 && s < from + 12 ? 200.0 : g;
            };
            const LaneState s = drive(f, car, road, known(car), 1);
            guesses += s.valid && s.left.c0 < -1.9f;
        }
    };
    creep(finder, 30);
    CHECK(guesses == 0);
    // Without knowledge of the lane it takes some metres of road to believe in lines.
    car.speed = 1;
    creep(fresh, 12);
    CHECK(guesses == 0);
}

/// The phone was just mounted: nothing is known about the angles.
void unknownPose() {
    for (const double pitch : {-1.0, 4.0}) {
        Road road = scene::lane(3.6);
        road.stripes.push_back({5.4, 0.15, 4, 12});
        Car car;
        car.pose.pitch = static_cast<float>(pitch * kDegree);
        car.pose.yaw = static_cast<float>(-2.5 * kDegree);
        car.pose.height = 1.25f;
        LaneFinder finder;
        const LaneState s = drive(finder, car, road, CameraPose(), 40);
        float u, v, c, tu, tv;
        CHECK(finder.vanishingPoint(u, v, c));
        const RoadView view{car.cam, car.pose, 0};
        CHECK(view.toPixel(1e5f, 0, 0, tu, tv));
        NEAR(u, tu, 4); NEAR(v, tv, 4);
        CHECK(s.valid);
        NEAR(s.width, 3.6, 0.15); NEAR(s.left.c0, -1.8, 0.12);
    }
}

/// In a long bend the lines still tell where the car is going, not where the road goes.
void directionInBend() {
    for (const double radius : {-600.0, 600.0}) {
        Road road = scene::lane(3.6, 1 / radius);
        road.stripes.push_back({5.4, 0.15, 4, 12});
        Car car;
        car.speed = 20;
        car.follow(road);
        car.pose.pitch = static_cast<float>(3 * kDegree);
        LaneFinder finder;
        drive(finder, car, road, CameraPose(), 40);
        float u, v, c, tu, tv;
        CHECK(finder.vanishingPoint(u, v, c));
        const RoadView view{car.cam, car.pose, 0};
        CHECK(view.toPixel(1e5f, 0, 0, tu, tv));
        NEAR(u, tu, 1); NEAR(v, tv, 1);
    }
}

void steady() {
    // The body dives by one degree without notice; lines may hardly move.
    const Road road = scene::lane(3.6);
    Car car;
    LaneFinder finder;
    drive(finder, car, road, known(car), 20);
    double most = 0, ahead = 0;
    for (int i = 0; i < 30; ++i) {
        car.bump = static_cast<float>(kDegree * std::sin(0.8 * i));
        const LaneState s = drive(finder, car, road, known(car), 1);
        CHECK(s.valid);
        most = std::max({most, std::fabs(s.left.c0 + 1.8), std::fabs(s.right.c0 - 1.8)});
        ahead = std::max({ahead, std::fabs(s.left.at(30) + 1.8), std::fabs(s.right.at(30) - 1.8)});
    }
    CHECK(most < 0.05);
    CHECK(ahead < 0.15);
}

void extremeInput() {
    LaneFinder finder;
    Car car;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto sane = [](const LaneState& s) {
        for (const LaneLine* l : {&s.left, &s.right, &s.left2, &s.right2})
            if (!std::isfinite(l->c0 + l->c1 + l->c2 + l->c3 + l->confidence + l->x_end)) return false;
        return std::isfinite(s.width + s.curvature);
    };
    Image none;
    CHECK(empty(finder.update(none, known(car), car.ego())));
    Image wrong = car.look(scene::lane());
    wrong.gray.resize(100);                         // smaller than announced
    CHECK(empty(finder.update(wrong, known(car), car.ego())));
    for (int level : {0, 255}) {
        Image flat = car.look(scene::lane());
        std::fill(flat.gray.begin(), flat.gray.end(), static_cast<uint8_t>(level));
        CHECK(empty(finder.update(flat, known(car), car.ego())));
    }
    drive(finder, car, scene::lane(), known(car), 15);
    EgoMotion bad = car.ego();
    bad.speed = bad.yaw_rate = bad.pitch_offset = nan;
    CameraPose broken = known(car);
    broken.pitch = broken.height = nan;
    for (int i = 0; i < 5; ++i) {
        car.move(0.1);
        CHECK(sane(finder.update(car.look(scene::lane()), known(car), bad)));
        CHECK(sane(finder.update(car.look(scene::lane()), broken, car.ego())));
    }
    CHECK(drive(finder, car, scene::lane(), known(car), 20).valid);      // recovers

    // No speed at all: lines are still found.
    LaneFinder slow;
    LaneState s;
    for (int i = 0; i < 25; ++i) { car.move(0.1); s = slow.update(car.look(scene::lane()), known(car), EgoMotion()); }
    CHECK(s.valid);
    NEAR(s.width, 3.6, 0.1);

    // Two seconds without pictures: start from nothing, even if the lines look the same.
    car.t += 2;
    CHECK(empty(slow.update(car.look(scene::lane()), known(car), EgoMotion())));
    CHECK(drive(finder, car, scene::lane(), known(car), 20).valid);
    car.t -= 50;                                    // the clock jumps back
    CHECK(sane(finder.update(car.look(scene::lane()), known(car), car.ego())));

    finder.reset();
    CHECK(empty(finder.update(none, known(car), car.ego())));
}

} // namespace

int main() {
    straightRoad();
    widthsAndBends();
    otherPictures();
    missingBorder();
    divergingBorder();
    shortProof();
    staysSilent();
    jam();
    unknownPose();
    directionInBend();
    steady();
    extremeInput();
    return REPORT();
}
