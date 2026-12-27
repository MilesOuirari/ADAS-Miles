/// What the demo claims to see must match what a phone behind the windscreen could see.
#include "../../src/demo/sensor.hpp"
#include "check.hpp"
#include "world/RoadModel.hpp"
#include <memory>

using namespace miles;
using namespace miles::demo;

namespace {

/// A straight road, the own car in lane 2, and whatever a test puts there.
struct Stage {
    adas::EgoState     ego;
    adas::ObjectList   objects;
    adas::RoadModel    road;
    adas::RoadFeatures features;
    Sensor             sensor{1};

    Stage() {
        ego.lane_x = 1.75f;
        ego.speed_kph = 72;
    }
    /// `gap` from our bumper to its rear, `side` from our middle.
    adas::ObjectData& put(uint32_t id, float gap, float side, adas::ObjectClass c = adas::ObjectClass::CAR) {
        adas::ObjectData& o = objects.objects[objects.count++];
        o.id = id; o.class_id = c;
        o.length = c == adas::ObjectClass::TRUCK ? 10.0f : c == adas::ObjectClass::PEDESTRIAN ? 0.5f : 4.5f;
        o.width  = c == adas::ObjectClass::TRUCK ? 2.5f : c == adas::ObjectClass::PEDESTRIAN ? 0.5f : 1.8f;
        o.height = c == adas::ObjectClass::TRUCK ? 3.6f : c == adas::ObjectClass::PEDESTRIAN ? 1.75f : 1.5f;
        o.s = ego.world_y + 2.3f + gap + 0.5f * o.length;
        o.d = ego.lane_x + side;
        o.speed = 20;
        return o;
    }
    void run(float seconds) {
        for (float t = 0; t < seconds; t += 1 / 60.0f) sensor.look({ego, objects, road.geometry(), features}, 0, 0, 1 / 60.0f);
    }
    size_t seen() const { return sensor.tracks().size(); }
};

void whatIsSeen() {
    Stage s;
    s.put(1, 40, 0);
    s.run(0.2f);
    CHECK(s.seen() == 0);                      // nobody is recognised at once
    s.run(0.3f);
    CHECK(s.seen() == 1);
    CHECK(!s.sensor.tracks()[0].reliable && s.sensor.lead() == 0);
    s.run(1);
    const Track& t = s.sensor.tracks()[0];
    CHECK(t.reliable && t.in_path && s.sensor.lead() == t.id);
    NEAR(t.x, 40, 2.1);
    CHECK(std::fabs(t.x - 40) > 1e-4f);        // measured, so never exact
    NEAR(t.y, 0, 0.12);
    NEAR(t.vx, 0, 0.3);
    CHECK(t.cls == ObjClass::CAR);

    s.objects.count = 0;
    s.run(0.2f);
    CHECK(s.seen() == 1);                      // short gaps are bridged
    s.run(0.5f);
    CHECK(s.seen() == 0 && s.sensor.lead() == 0);
}

void whatIsNotSeen() {
    const auto count = [](float gap, float side, adas::ObjectClass c) {
        Stage s;
        s.put(1, gap, side, c);
        s.run(2);
        return s.seen();
    };
    using adas::ObjectClass;
    CHECK(count(75, 0, ObjectClass::CAR) == 1);
    CHECK(count(86, 0, ObjectClass::CAR) == 0);            // too far
    CHECK(count(40, 0, ObjectClass::PEDESTRIAN) == 1);
    CHECK(count(50, 0, ObjectClass::PEDESTRIAN) == 0);
    CHECK(count(-20, 0, ObjectClass::CAR) == 0);           // behind
    CHECK(count(-4, 3.5f, ObjectClass::CAR) == 0);         // next to us
    CHECK(count(4, 10, ObjectClass::CAR) == 0);            // outside the picture
    CHECK(count(40, 10, ObjectClass::CAR) == 1);

    Stage s;
    s.put(1, 15, 0, ObjectClass::TRUCK);
    s.put(2, 45, 0);                                       // hidden behind the truck
    s.put(3, 45, 7);
    s.run(2);
    CHECK(s.seen() == 2);
    for (const Track& t : s.sensor.tracks()) CHECK(t.x < 20 || t.y > 5);

    Stage above;
    above.put(1, 15, 0);
    above.put(2, 40, 0, ObjectClass::TRUCK);               // stands out above the car
    above.run(2);
    CHECK(above.seen() == 2);
}

void crossingTraffic() {
    Stage s;
    adas::ObjectData& o = s.put(1, 20, 0);
    o.yaw = 1.5708f; o.speed = 0; o.lateral_speed = 8;     // drives to the right in front of us
    s.ego.speed_kph = 0;
    s.run(2);
    CHECK(s.seen() == 1);
    const Track& t = s.sensor.tracks()[0];
    NEAR(t.x, 20 + 0.5 * (4.5 - 1.8), 1.0);                // its side is the nearest part
    NEAR(t.vy, 8, 0.4);
    CHECK(t.in_path && s.sensor.lead() == 0);              // in the way, but nobody follows it
}

void lanes() {
    Stage s;
    s.run(1);
    const LaneState& l = s.sensor.lanes();
    CHECK(l.valid);
    NEAR(l.left.c0, -1.75, 0.05);
    NEAR(l.right.c0, 1.75, 0.05);
    NEAR(l.left2.c0, -5.25, 0.05);
    NEAR(l.right2.at(20), 5.25, 0.15);
    CHECK(l.left.dashed && l.right.dashed && l.left2.dashed && !l.right2.dashed);
    CHECK(l.right2.confidence > 0.3f && l.right2.confidence < l.right.confidence);

    s.ego.lane_x = -5.25f;                                 // leftmost lane: nothing beyond the edge
    s.run(1);
    CHECK(l.valid && !l.left.dashed && l.left2.confidence == 0);

    s.features.intersections[0].stop_line_s = 25;          // the lines end where a junction begins
    s.features.intersection_count = 1;
    s.run(1);
    CHECK(l.valid);
    NEAR(l.left.x_end, 25 - 0.6, 0.1);
    s.features.intersections[0].stop_line_s = 5;
    s.run(1);
    CHECK(!l.valid && l.left.confidence == 0);
    s.features.intersections[0].stop_line_s = -27;         // and begin again behind it
    s.run(1);
    CHECK(l.valid);
}

/// In a bend the lines must follow the road, not a straight view.
void bend() {
    Stage s;
    s.road.reset(0.12f, 3);
    s.ego.world_y = 400;
    s.road.update(400);
    s.run(1);
    const LaneState& l = s.sensor.lanes();
    const float k = s.road.curvatureAt(400);
    CHECK(std::fabs(k) > 2e-4f);
    NEAR(l.curvature, k, 1e-5);
    for (const float x : {10.0f, 30.0f, 50.0f}) {
        // Integrate the road's own curvature: an independent way to its shape.
        double heading = 0, y = 0;
        for (double q = 0; q < static_cast<double>(x); q += 0.01) { heading += 0.01 * static_cast<double>(s.road.curvatureAt(400.6f + static_cast<float>(q))); y += 0.01 * std::sin(heading); }
        NEAR(0.5 * (l.left.at(x) + l.right.at(x)), y, 0.08 + 0.002 * static_cast<double>(x));
    }
}

} // namespace

int main() {
    whatIsSeen();
    whatIsNotSeen();
    crossingTraffic();
    lanes();
    bend();
    return REPORT();
}
