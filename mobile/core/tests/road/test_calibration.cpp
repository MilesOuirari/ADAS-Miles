#include "check.hpp"
#include "road/test_lanes_scene.hpp"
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

    /// Drives `seconds` or until the calibration becomes valid (or invalid); returns the time needed.
    enum Until { END, VALID, INVALID };
    double drive(double seconds, Until until = END) {
        const double begin = car.t;
        while (car.t - begin < seconds) {
            car.move(0.1);
            EgoMotion ego = car.ego();
            ego.speed_sigma = speed_sigma;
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
        CHECK(time > 8); CHECK(time < 40);              // not from two pictures, but soon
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
        CHECK(r.drive(15, Rig::INVALID) < 14);                  // no distances until it is known again
        r.drive(20, Rig::VALID);
        CHECK(r.calibrator.pose().valid);
        compare(r.calibrator.pose(), r.car.pose, 0.3, 0.05);
    }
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
    CHECK(same.drive(30, Rig::VALID) < 8);
    CHECK(same.calibrator.pose().valid);
    compare(same.calibrator.pose(), same.car.pose, 0.3, 0.04);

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

} // namespace

int main() {
    findsPose();
    needsMovement();
    noticesMovedPhone();
    noticesSmallMoves();
    noticesRollOnSmoothRoad();
    laneChangeIsNoMove();
    savedPose();
    withoutMarkings();
    extremeInput();
    return REPORT();
}
