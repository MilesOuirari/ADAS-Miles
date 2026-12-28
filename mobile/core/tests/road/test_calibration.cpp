#include "check.hpp"
#include "road/test_lanes_scene.hpp"
#include "road/test_motion_sim.hpp"
#include <memory>
#include <limits>

using namespace miles;
using scene::Car;
using scene::Road;
using scene::kDegree;

namespace {

/// The software in the car: lane finder and calibrator work together as in the engine.
struct Rig {
    LaneFinder   finder;
    Calibrator   calibrator;
    MotionFilter motion;                        // without sensors: no help from gravity
    Car          car;
    Road         road = scene::lane(3.6);
    float        speed_sigma = 0.2f;
    bool         lanes_known = true;            // false: only the vanishing point is passed on
    std::unique_ptr<sim::Drive> sensors;        // of the phone; without them the own movement is simply known
    CameraPose   from, by;                      // The phone is turned by `by` ...
    double       turned = 1e9, takes = 0.4;     // ... from this moment on, within `takes` seconds
    bool         only_felt = false;             // The camera does not see the turn

    /// Drives `seconds` or until the calibration becomes valid (or invalid); returns the time needed.
    enum Until { END, VALID, INVALID };
    double drive(double seconds, Until until = END) {
        const double begin = car.t;
        while (car.t - begin < seconds) {
            car.move(0.1);
            EgoMotion ego = car.ego();
            ego.speed_sigma = speed_sigma;
            if (sensors) ego = feel();
            const Image picture = car.look(road);
            const LaneState lanes = finder.update(picture, calibrator.pose(), ego);
            calibrator.update(picture, finder, lanes_known ? lanes : LaneState(), ego, motion);
            const CameraPose p = calibrator.pose();
            sane &= p.progress >= 0 && p.progress <= 1 && p.valid == (p.progress == 1) &&
                    std::isfinite(p.pitch + p.yaw + p.roll + p.height);
            if ((until == VALID && p.valid) || (until == INVALID && !p.valid)) break;
        }
        return car.t - begin;
    }
    bool sane = true;

    /// Lets the phone have sensors, which `motion` gets to see.
    void addSensors() {
        sim::Setup s;
        s.start_speed = car.speed;
        car.t = 0;
        from = car.pose;
        sensors = std::make_unique<sim::Drive>(s);
    }
    CameraPose mountAt(double t) const {
        const float k = static_cast<float>(0.5 - 0.5 * std::cos(sim::kPi * std::clamp((t - turned) / takes, 0.0, 1.0)));
        CameraPose p = from;
        p.pitch += k * by.pitch; p.yaw += k * by.yaw; p.roll += k * by.roll;
        return p;
    }
    void turn(double pitch, double yaw, double roll) {
        from = mountAt(car.t);
        by.pitch = static_cast<float>(pitch * kDegree);
        by.yaw = static_cast<float>(yaw * kDegree);
        by.roll = static_cast<float>(roll * kDegree);
        turned = car.t;
    }
    EgoMotion feel() {
        while (sensors->now.t < car.t) {
            const CameraPose p = mountAt(sensors->now.t);
            sensors->s.pitch = p.pitch; sensors->s.yaw = p.yaw; sensors->s.roll = p.roll;
            sensors->run(motion, sensors->now.t + 0.005, [](const sim::Truth&, const EgoMotion&) {});
        }
        if (!only_felt) car.pose = mountAt(car.t);
        car.speed = static_cast<float>(sensors->now.speed);
        car.bump = static_cast<float>(sensors->now.body);       // The camera nods with the car
        return motion.at(car.t);
    }
    /// Seconds with a wrong pose that claims to be right, and without any.
    struct Time { double wrong = 0, none = 0; };
    Time judge(double seconds) {
        Time sum;
        for (int i = 0; i < static_cast<int>(10 * seconds + 0.5); ++i) {
            drive(0.05);
            const CameraPose p = calibrator.pose();
            const bool right = std::fabs(p.pitch - car.pose.pitch) < 0.6 * kDegree && std::fabs(p.yaw - car.pose.yaw) < 0.8 * kDegree &&
                               std::fabs(p.roll - car.pose.roll) < 2 * kDegree;
            if (!p.valid) sum.none += 0.1; else if (!right) sum.wrong += 0.1;
        }
        return sum;
    }
};

void aim(Car& car, double pitch, double yaw, double roll, double height) {
    car.pose.pitch = static_cast<float>(pitch * kDegree);
    car.pose.yaw = static_cast<float>(yaw * kDegree);
    car.pose.roll = static_cast<float>(roll * kDegree);
    car.pose.height = static_cast<float>(height);
}

void compare(const CameraPose& got, const CameraPose& truth, double angle, double size) {
    NEAR(got.pitch / kDegree, truth.pitch / kDegree, angle);
    NEAR(got.yaw / kDegree, truth.yaw / kDegree, angle);
    NEAR(got.roll / kDegree, truth.roll / kDegree, 3 * angle);
    NEAR(got.height / truth.height, 1, size);
}

void findsPose() {
    struct Case { double pitch, yaw, roll, height, width; };
    for (const Case& c : {Case{3.5, -1.5, 1.0, 1.15, 3.6}, Case{-1.0, 3.0, -1.5, 1.45, 3.25}}) {
        Rig r;
        aim(r.car, c.pitch, c.yaw, c.roll, c.height);
        r.road = scene::lane(c.width);
        CHECK(!r.calibrator.pose().valid);
        const double time = r.drive(60, Rig::VALID);
        CHECK(r.calibrator.pose().valid);
        CHECK(time > 4); CHECK(time < 10);              // not from two pictures, but soon
        compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
        r.drive(15);
        CHECK(r.calibrator.pose().valid);
        compare(r.calibrator.pose(), r.car.pose, 0.25, 0.04);
        CHECK(r.sane);
    }
}

void needsMovement() {
    Rig standing;
    standing.car.speed = 0;
    standing.drive(20);
    CHECK(standing.calibrator.pose().progress < 0.1f);

    Rig unknown;                                        // no GPS: the speed is not known
    unknown.speed_sigma = kInf;
    unknown.drive(20);
    CHECK(unknown.calibrator.pose().progress < 0.1f);

    Rig dark;                                           // nothing to see
    dark.road = Road();
    dark.road.grain = 0;
    dark.drive(20);
    CHECK(!dark.calibrator.pose().valid);
}

void noticesMovedPhone() {
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.drive(60, Rig::VALID);
    CHECK(r.calibrator.pose().valid);
    r.drive(5);
    aim(r.car, 4.5, -2.0, 0, 1.3);
    const double noticed = r.drive(15, Rig::INVALID);
    CHECK(!r.calibrator.pose().valid);
    CHECK(noticed < 8);
    r.drive(40, Rig::VALID);
    CHECK(r.calibrator.pose().valid);
    r.drive(5);
    compare(r.calibrator.pose(), r.car.pose, 0.3, 0.05);
}

/// The holder sinks a little or somebody touches the phone: too little to see at once,
/// but distances would be wrong for as long as it takes to forget the old position.
void noticesSmallMoves() {
    struct Case { double pitch, yaw, roll, height; };
    for (const Case& c : {Case{0.8, 0, 0, 0}, Case{-0.8, 0, 0, 0}, Case{0, 1.0, 0, 0}, Case{0, 0, 5, 0}, Case{0, 0, 0, -0.15}}) {
        Rig r;
        aim(r.car, 2, 0, 0, 1.3);
        r.drive(60, Rig::VALID);
        CHECK(r.calibrator.pose().valid);
        r.drive(12);
        aim(r.car, 2 + c.pitch, c.yaw, c.roll, 1.3 + c.height);
        double needed = 0;                                      // until it is no longer shown as valid, or right again
        const auto right = [&r] {
            const CameraPose& got = r.calibrator.pose(), & truth = r.car.pose;
            return std::fabs(got.pitch - truth.pitch) < 0.4 * kDegree && std::fabs(got.yaw - truth.yaw) < 0.5 * kDegree &&
                   std::fabs(got.roll - truth.roll) < 1.5 * kDegree && std::fabs(got.height / truth.height - 1) < 0.06;
        };
        while (needed < 20 && r.calibrator.pose().valid && !right()) needed += r.drive(0.1);
        std::printf("moved by %.1f %.1f %.1f deg, %.2f m: noticed after %.1f s\n", c.pitch, c.yaw, c.roll, c.height, needed);
        CHECK(needed < 14);
        r.drive(20, Rig::VALID);
        r.drive(3);
        CHECK(r.calibrator.pose().valid);
        compare(r.calibrator.pose(), r.car.pose, 0.3, 0.05);
    }
}

/// The sensors feel a slip long before the camera can be sure of it.
void feelsMoves() {
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.addSensors();
    r.drive(60, Rig::VALID);
    CHECK(r.calibrator.pose().valid);
    r.drive(14);                                                // the sensors have to learn how this car shakes
    struct Case { double pitch, yaw, roll; };
    for (const Case& c : {Case{1.2, 0, 0}, Case{-1.2, 0, 0}, Case{0, 1.6, 0}, Case{0, 0, 5}, Case{-1.8, -1.8, -4}}) {
        r.turn(c.pitch, c.yaw, c.roll);
        const Rig::Time t = r.judge(9);
        std::printf("felt %.1f %.1f %.1f deg: pose wrong for %.1f s, missing for %.1f s\n", c.pitch, c.yaw, c.roll, t.wrong, t.none);
        CHECK(t.wrong < 2.2);
        CHECK(t.none < 0.5);                                    // Small and well measured: no need to stop
        compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
    }

    // Somebody aims the phone anew: no distances until the road has confirmed it.
    r.turn(9, -5, 4);
    r.takes = 0.7;
    const Rig::Time t = r.judge(20);
    std::printf("aimed anew: pose wrong for %.1f s, missing for %.1f s\n", t.wrong, t.none);
    CHECK(t.wrong < 1);
    CHECK(t.none > 1);
    CHECK(r.calibrator.pose().valid);
    compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);

    // The sensors are wrong for once: the camera takes it back.
    r.only_felt = true;
    r.takes = 0.4;
    r.turn(2, 0, 0);
    r.drive(1.6);
    const Rig::Time lie = r.judge(10);
    std::printf("felt but not real: pose wrong for %.1f s, missing for %.1f s\n", lie.wrong, lie.none);
    CHECK(lie.wrong + lie.none < 6);
    compare(r.calibrator.pose(), r.car.pose, 0.3, 0.05);
    CHECK(r.sane);
}

/// Too little for the sensors alone, or too slow a road: then the camera has to agree, which takes seconds only.
void confirmsWeakSigns() {
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.car.speed = 10;
    r.addSensors();
    r.drive(60, Rig::VALID);
    CHECK(r.calibrator.pose().valid);
    r.drive(15);
    r.turn(0.85, 0, 0);
    const Rig::Time t = r.judge(12);
    std::printf("weak sign: pose wrong for %.1f s, missing for %.1f s\n", t.wrong, t.none);
    CHECK(t.wrong < 5);
    compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
}

void noticesRollOnSmoothRoad() {
    // Only rough asphalt shows roll and height, and here it is rare; the lines go on all the time.
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.drive(60, Rig::VALID);
    CHECK(r.calibrator.pose().valid);
    r.drive(12);
    r.road.stripes = {{-1.8, 0.15, 0, 0}, {1.8, 0.15, 0, 0}};
    r.car.pose.roll = static_cast<float>(5 * kDegree);
    for (int i = 0; i < 5; ++i) {
        r.road.grain = 0;
        r.drive(9.4);
        r.road.grain = 10;
        r.drive(1.1);
    }
    CHECK(r.calibrator.pose().valid);
    compare(r.calibrator.pose(), r.car.pose, 0.3, 0.05);
}

void laneChangeIsNoMove() {
    // For some seconds the lines point 2.3 degrees away from the driving direction.
    for (const bool lanes_known : {true, false}) {
        Rig r;
        r.lanes_known = lanes_known;
        r.car.pose.pitch = static_cast<float>(2 * kDegree);
        r.road.stripes = {{-1.8, 0.15, 4, 12}, {1.8, 0.15, 4, 12}, {5.4, 0.15, 0, 0}};
        r.drive(60, Rig::VALID);
        CHECK(r.calibrator.pose().valid);
        r.drive(3);
        r.car.heading = 2.3 * kDegree;
        CHECK(r.drive(3.5, Rig::INVALID) > 3.4);
        compare(r.calibrator.pose(), r.car.pose, 0.3, 0.05);
        r.car.heading = 0;
        CHECK(r.drive(15, Rig::INVALID) > 14.9);
        compare(r.calibrator.pose(), r.car.pose, 0.3, 0.05);
    }
}

void savedPose() {
    CameraPose saved;
    saved.pitch = static_cast<float>(3 * kDegree);
    saved.yaw = static_cast<float>(1 * kDegree);
    saved.height = 1.2f;
    saved.progress = 1;
    saved.valid = true;

    Rig same;
    aim(same.car, 3.1, 0.9, 0.2, 1.21);
    same.calibrator.restore(saved);
    CHECK(!same.calibrator.pose().valid);               // only a claim until the road confirms it
    NEAR(same.calibrator.pose().pitch, saved.pitch, 0.2 * kDegree);
    CHECK(same.drive(30, Rig::VALID) < 2.5);
    CHECK(same.calibrator.pose().valid);
    compare(same.calibrator.pose(), same.car.pose, 0.3, 0.04);
    CHECK(same.drive(20, Rig::INVALID) > 19.9);         // and it stays
    compare(same.calibrator.pose(), same.car.pose, 0.25, 0.04);

    Rig other;                                          // another holder, another car
    aim(other.car, -0.5, 3.5, 0, 1.45);
    other.calibrator.restore(saved);
    other.drive(60, Rig::VALID);
    CHECK(other.calibrator.pose().valid);
    compare(other.calibrator.pose(), other.car.pose, 0.4, 0.05);

    for (const float wrong : {std::numeric_limits<float>::quiet_NaN(), 5.0f, -5.0f}) {
        Calibrator c;
        CameraPose broken = saved;
        broken.pitch = wrong;
        c.restore(broken);
        CHECK(std::isfinite(c.pose().pitch) && std::fabs(c.pose().pitch) < 0.1f);
        broken = saved;
        broken.height = wrong;
        c.restore(broken);
        CHECK(c.pose().height > 1 && c.pose().height < 1.6f);
    }
}

/// Position of the last drive in this holder.
CameraPose lastTime(double pitch, double yaw, double height) {
    Car c;
    aim(c, pitch, yaw, 0, height);
    c.pose.valid = true;
    return c.pose;
}

/// Each witness alone is enough for the old position: a road without lines, and one without any texture.
void savedPoseWithLittleToSee() {
    for (const bool lines : {true, false}) {
        Rig r;
        aim(r.car, 2, 0.5, 0, 1.3);
        r.car.speed = 14;
        if (lines) r.road.grain = 0; else r.road.stripes.clear();
        r.calibrator.restore(lastTime(2.2, 0.3, 1.3));
        const double needed = r.drive(30, Rig::VALID);
        std::printf("last position, %s: valid after %.1f s\n", lines ? "lines only" : "no lines", needed);
        CHECK(needed < 4);
        compare(r.calibrator.pose(), r.car.pose, 0.35, 0.05);
    }
}

/// Another holder, another car, or somebody turned the phone. Until the road has told so there are no distances.
void wrongSavedPose() {
    struct Case { double pitch, yaw, height; };
    for (const Case& c : {Case{2, 0, 0}, Case{-2, 0, 0}, Case{5, 0, 0}, Case{-5, 0, 0}, Case{10, 0, 0}, Case{-10, 0, 0}, Case{0, 2, 0}, Case{0, -5, 0},
                          Case{0, 10, 0}, Case{3, -4, 0.2}, Case{0, 0, 0.2}, Case{0, 0, -0.2}}) {
        Rig fresh, r;
        for (Rig* one : {&fresh, &r}) aim(one->car, 1, 0.5, 0, 1.3);
        const double usual = fresh.drive(60, Rig::VALID);
        r.calibrator.restore(lastTime(1 + c.pitch, 0.5 + c.yaw, 1.3 + c.height));
        double wrong = 0, size = 0;
        for (double t = 0; t < usual + 3; t += 0.1) {
            wrong += r.judge(0.1).wrong;
            const CameraPose p = r.calibrator.pose();
            if (p.valid && std::fabs(p.height / r.car.pose.height - 1) > 0.1) size += 0.1;
        }
        std::printf("last position wrong by %.0f %.0f deg, %.1f m: shown as valid for %.1f s\n", c.pitch, c.yaw, c.height, wrong + size);
        CHECK(wrong == 0);
        CHECK(size == 0);
        CHECK(r.calibrator.pose().valid);
        compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
    }
}

/// Painted lines on a road without texture: they alone have to tell what is wrong with the old position.
void wrongSavedPoseOnSmoothRoad() {
    Rig fresh, touched, other;
    for (Rig* r : {&fresh, &touched, &other}) {
        aim(r->car, 1, 0.5, 0, 1.3);
        r->car.speed = 14;
        r->road.grain = 0;
        if (r != &touched) r->road.stripes = {{-1.8, 0.15, 4, 12}, {1.8, 0.15, 4, 12}};
    }
    const double usual = fresh.drive(40, Rig::VALID);

    touched.calibrator.restore(lastTime(2, 0.5, 1.3));  // the same holder, one degree lower
    const Rig::Time t = touched.judge(8);
    CHECK(t.wrong == 0);
    CHECK(t.none < 7);
    CHECK(touched.calibrator.pose().valid);
    compare(touched.calibrator.pose(), touched.car.pose, 0.35, 0.05);

    // Where the old position would have them, there are no lines: without a look back at the usual one they are never found.
    other.calibrator.restore(lastTime(11, 0.5, 1.3));
    const double needed = other.drive(40, Rig::VALID);
    std::printf("no texture: last position 1 deg wrong: missing for %.1f s, 10 deg wrong: valid after %.1f s, without it %.1f s\n", t.none, needed, usual);
    CHECK(needed < usual + 3);
    compare(other.calibrator.pose(), other.car.pose, 0.4, 0.05);
}

/// Lines confirm the angles, but they know nothing about the height. As soon as the road shows some texture, it decides.
void wrongSavedHeight() {
    for (const double off : {0.2, -0.2}) {
        Rig r;
        aim(r.car, 1, 0.5, 0, 1.3);
        r.road.grain = 0;
        r.calibrator.restore(lastTime(1, 0.5, 1.3 + off));
        CHECK(r.drive(3, Rig::VALID) < 3);
        r.road.grain = 10;
        double wrong = 0;
        bool kept = true;
        for (int i = 0; i < 100; ++i) {
            r.drive(0.05);
            const CameraPose p = r.calibrator.pose();
            if (p.valid && std::fabs(p.height / r.car.pose.height - 1) > 0.06) wrong += 0.1;
            kept &= p.valid;
        }
        CHECK(kept);                                    // Only the height was wrong: no reason to forget the angles
        std::printf("last height wrong by %.1f m, confirmed by lines: shown for %.1f s more\n", off, wrong);
        CHECK(wrong < 1.8);
        CHECK(r.calibrator.pose().valid);
        compare(r.calibrator.pose(), r.car.pose, 0.35, 0.05);
    }
}

/// A motorway at night: painted lines, and of the asphalt only a spot here and there.
Road darkMotorway(double lane_width, bool spots) {
    Road road = scene::lane(lane_width);
    road.asphalt = 25;
    road.paint = 90;
    road.sky = 8;
    road.grain = 0;
    road.noise = 1;
    if (spots) road.extra = [](double along, double across, double gray) {
        const int a = static_cast<int>(std::floor(along)), b = static_cast<int>(std::floor(across));
        if (Car::random(a, b) < 0.99 || std::fabs(gray - 25) > 5) return gray;
        return gray + 15 * Car::random(static_cast<int>(std::floor(along / 0.2)), static_cast<int>(std::floor(across / 0.2)));
    };
    return road;
}

/// The first drive with the app begins on a dark motorway: distances and warnings must not take a minute.
void darkFirstDrive() {
    struct Case { double height, lane_width; bool spots; double most; };
    for (const Case& c : {Case{1.15, 3.65, true, 6}, Case{1.45, 3.75, true, 6}, Case{1.15, 3.65, false, 12}, Case{1.4, 3.5, false, 7}}) {
        Rig r;
        aim(r.car, 2, -1, 0.5, c.height);
        r.car.speed = 31;
        r.road = darkMotorway(c.lane_width, c.spots);
        r.addSensors();                                 // On a road without texture only gravity tells roll
        const double needed = r.drive(30, Rig::VALID);
        const CameraPose p = r.calibrator.pose();
        std::printf("dark motorway, camera %.2f m high, %s: valid after %.1f s, height %+.0f %% off\n", c.height,
                    c.spots ? "some spots" : "lines only", needed, 100 * (p.height / r.car.pose.height - 1));
        CHECK(p.valid);
        CHECK(needed < c.most);
        NEAR(p.pitch / kDegree, r.car.pose.pitch / kDegree, 0.35);
        NEAR(p.height / c.height, 1, 0.08);
    }
}

/// An old height that is 0.2 m wrong, in the dark: lines confirm the angles, and what the road shows is not much.
void wrongSavedHeightInTheDark() {
    struct Case { double speed, lane_width; bool spots; double off; };
    for (const Case& c : {Case{31, 3.65, true, 0.2}, Case{31, 3.65, true, -0.2}, Case{31, 3.65, false, 0.2}, Case{31, 3.65, false, -0.2},
                          Case{20, 3.6, true, 0.2}, Case{20, 3.3, true, 0.2}}) {
        Rig r;
        aim(r.car, 2, -1, 0, 1.3);
        r.car.speed = c.speed;
        r.road = darkMotorway(c.lane_width, c.spots);
        r.calibrator.restore(lastTime(2, -1, 1.3 + c.off));
        double wrong = 0, none = 0;
        for (int i = 0; i < 120; ++i) {
            r.drive(0.05);
            const CameraPose p = r.calibrator.pose();
            if (!p.valid) none += 0.1; else if (std::fabs(p.height / r.car.pose.height - 1) > 0.1) wrong += 0.1;
        }
        std::printf("dark road, %.0f m/s, last height wrong by %.1f m, %s: shown for %.1f s, nothing for %.1f s\n", c.speed, c.off,
                    c.spots ? "some spots" : "lines only", wrong, none);
        CHECK(wrong < 0.5);
        CHECK(none < 4);
    }
}

/// Fast on a country road with narrow lanes, which are no reason to doubt the right old height.
void narrowCountryRoad() {
    for (const double height : {1.15, 1.4}) {
        Rig r;
        aim(r.car, 2, -1, 0, height);
        r.car.speed = 28;
        r.road = darkMotorway(3.0, false);
        r.calibrator.restore(lastTime(2, -1, height));
        double most = 0;
        for (int i = 0; i < 300; ++i) {
            r.drive(0.05);
            const CameraPose p = r.calibrator.pose();
            if (p.valid) most = std::max(most, std::fabs(static_cast<double>(p.height / r.car.pose.height) - 1));
        }
        std::printf("narrow country road, right last height: at most %.0f %% off\n", 100 * most);
        CHECK(r.calibrator.pose().valid);
        CHECK(most < 0.05);
    }
}

/// Only lines, and a height that would make the lane wider or narrower than any: that is no confirmation.
void strangeSavedHeight() {
    for (const double off : {0.3, 0.5, -0.4}) {
        Rig r;
        aim(r.car, 1, 0.5, 0, 1.3);
        r.road.grain = 0;
        r.calibrator.restore(lastTime(1, 0.5, 1.3 + off));
        double wrong = 0;
        for (int i = 0; i < 300; ++i) {
            r.drive(0.05);
            const CameraPose p = r.calibrator.pose();
            if (p.valid && std::fabs(p.height / r.car.pose.height - 1) > 0.1) wrong += 0.1;
        }
        std::printf("last height wrong by %.1f m, only lines: shown for %.1f s\n", off, wrong);
        CHECK(wrong == 0);
    }
}

/// The app starts while the car changes the lane: the lines point elsewhere for some seconds, the old position is still right.
void savedPoseInLaneChange() {
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.road.stripes = {{-1.8, 0.15, 4, 12}, {1.8, 0.15, 4, 12}, {5.4, 0.15, 0, 0}};
    r.car.heading = 2.3 * kDegree;
    r.calibrator.restore(lastTime(2, 0, 1.3));
    Rig::Time t = r.judge(3);
    r.car.heading = 0;
    const Rig::Time then = r.judge(6);
    std::printf("last position while changing the lane: wrong for %.1f s, missing for %.1f s\n", t.wrong + then.wrong, t.none + then.none);
    CHECK(t.wrong + then.wrong == 0);
    CHECK(t.none + then.none < 5);
    CHECK(r.calibrator.pose().valid);
    compare(r.calibrator.pose(), r.car.pose, 0.35, 0.05);
}

/// The phone is turned before the first metre: the old position turns with it.
void savedPoseTurned() {
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.car.speed = 20;
    r.addSensors();
    r.drive(3);
    r.calibrator.restore(lastTime(2, 0, 1.3));
    r.drive(0.3);
    r.turn(0, 4, 0);
    const Rig::Time t = r.judge(8);
    std::printf("last position, then turned: wrong for %.1f s, missing for %.1f s\n", t.wrong, t.none);
    CHECK(t.wrong < 1);
    CHECK(r.calibrator.pose().valid);
    compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
}

/// The driver starts the app and then takes the phone once more out of its holder.
void putBack() {
    CameraPose saved;
    saved.pitch = static_cast<float>(2 * kDegree);
    saved.height = 1.3f;
    saved.valid = true;
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.car.speed = 0;
    r.addSensors();
    r.calibrator.restore(saved);
    r.sensors->accel = [](double t) { return t > 20 && t < 28 ? 1.75 : 0.0; };
    r.takes = 0.8;
    r.drive(6);
    r.turn(35, 0, 60);
    r.drive(4);
    r.turn(-35, 0, -60);
    r.drive(12);
    MountTurn turn;
    CHECK(r.motion.mountTurn(r.motion.mountTurns() - 1, turn) && turn.kind == MountTurn::Kind::LOST);
    const double needed = r.drive(40, Rig::VALID);
    std::printf("taken out and put back: valid after %.1f s\n", needed);
    CHECK(r.calibrator.pose().valid);
    CHECK(needed < 4);
    r.drive(10);                                        // It still speeds up
    compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
}

/// A saved position that is no longer right must not blind the search on roads without markings.
void staleSavedPose() {
    CameraPose saved;
    saved.pitch = static_cast<float>(5 * kDegree);
    saved.yaw = static_cast<float>(1 * kDegree);
    saved.height = 1.3f;
    saved.valid = true;
    Rig r;
    aim(r.car, 2, 1, 0, 1.3);
    r.road.stripes.clear();
    r.car.speed = 14;
    r.calibrator.restore(saved);
    const double needed = r.drive(90, Rig::VALID);
    std::printf("saved position 3 deg wrong, no markings: valid after %.1f s\n", needed);
    CHECK(r.calibrator.pose().valid);
    CHECK(needed < 28);                                 // not later than without it
    compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
}

void withoutMarkings() {
    // Only the grain of the asphalt: pitch, yaw and height come from the known speed.
    Rig r;
    aim(r.car, 4.0, 2.0, 0, 1.35);
    r.road.stripes.clear();
    r.car.speed = 14;
    r.drive(60, Rig::VALID);
    CHECK(r.calibrator.pose().valid);
    compare(r.calibrator.pose(), r.car.pose, 0.4, 0.04);
}

void extremeInput() {
    Rig r;
    r.drive(3);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    EgoMotion bad = r.car.ego();
    bad.yaw_rate = bad.pitch_offset = nan;
    for (int i = 0; i < 5; ++i) {
        r.car.move(0.1);
        const Image picture = r.car.look(r.road);
        r.calibrator.update(picture, r.finder, LaneState(), bad, r.motion);
    }
    Image none;
    none.t = r.car.t + 0.1;
    r.calibrator.update(none, r.finder, LaneState(), r.car.ego(), r.motion);
    Image cut = r.car.look(r.road);
    cut.t = none.t + 0.1;
    cut.gray.resize(10);
    r.calibrator.update(cut, r.finder, LaneState(), r.car.ego(), r.motion);
    const CameraPose p = r.calibrator.pose();
    CHECK(std::isfinite(p.pitch + p.yaw + p.roll + p.height));
    r.car.t += 100;                                     // long gap, then on as usual
    r.drive(40, Rig::VALID);
    CHECK(r.calibrator.pose().valid);
    CHECK(r.sane);
    r.calibrator.reset();
    CHECK(!r.calibrator.pose().valid);
    CHECK(r.calibrator.pose().progress < 0.1f);
}

/// The camera of a standing car cannot tell whether the phone was turned.
void doubtsAtRedLight() {
    Rig r;
    aim(r.car, 2, 0, 0, 1.3);
    r.car.speed = 20;
    r.addSensors();
    r.drive(60, Rig::VALID);
    r.drive(5);
    const double t0 = r.car.t;
    r.sensors->accel = [t0](double t) { return t < t0 ? 0.0 : t < t0 + 10 ? -2.0 : t < t0 + 30 ? 0.0 : t < t0 + 38 ? 2.5 : 0.0; };
    r.drive(15);
    CHECK(r.calibrator.pose().valid);
    CHECK(r.car.speed < 0.1f);
    r.turn(0, 1.5, 0);
    const Rig::Time stands = r.judge(14);
    CHECK(stands.wrong < 2);
    CHECK(!r.calibrator.pose().valid);
    const Rig::Time drives = r.judge(20);
    std::printf("weak sign at a red light: pose wrong for %.1f s, then for %.1f s and missing for %.1f s\n", stands.wrong, drives.wrong, drives.none);
    CHECK(drives.wrong == 0);
    CHECK(drives.none < 15);
    CHECK(r.calibrator.pose().valid);
    compare(r.calibrator.pose(), r.car.pose, 0.4, 0.05);
}

} // namespace

int main() {
    findsPose();
    needsMovement();
    noticesMovedPhone();
    noticesSmallMoves();
    feelsMoves();
    confirmsWeakSigns();
    doubtsAtRedLight();
    noticesRollOnSmoothRoad();
    laneChangeIsNoMove();
    savedPose();
    savedPoseWithLittleToSee();
    wrongSavedPose();
    wrongSavedPoseOnSmoothRoad();
    wrongSavedHeight();
    darkFirstDrive();
    wrongSavedHeightInTheDark();
    narrowCountryRoad();
    strangeSavedHeight();
    savedPoseInLaneChange();
    savedPoseTurned();
    putBack();
    staleSavedPose();
    withoutMarkings();
    extremeInput();
    return REPORT();
}
