/**
 * @file test_planner.cpp
 * @brief Closed-loop tests of the driving functions: PlannerSWC drives the real
 *        EgoVehicleSWC past objects that the test moves itself, HudSWC watches.
 */

#include "swc/EgoVehicleSWC.hpp"
#include "swc/HudSWC.hpp"
#include "swc/PlannerSWC.hpp"
#include "world/RoadMath.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace adas;

static int tests_passed = 0;
static int tests_total  = 0;

#define TEST(name) \
    do { tests_total++; std::cout << "  [TEST] " << name << "... "; } while(0)
#define PASS(info) \
    do { tests_passed++; std::cout << "PASS  (" << info << ")" << std::endl; } while(0)
#define ASSERT_TRUE(expr) \
    do { if (!(expr)) { std::cout << "FAIL: " #expr << std::endl; return; } } while(0)
#define ASSERT_LE(a, b) \
    do { if (!((a) <= (b))) { std::cout << "FAIL: " #a " = " << (a) << ", allowed <= " << (b) << std::endl; return; } } while(0)
#define ASSERT_GE(a, b) \
    do { if (!((a) >= (b))) { std::cout << "FAIL: " #a " = " << (a) << ", required >= " << (b) << std::endl; return; } } while(0)

namespace {

constexpr float32 kDt = 1.0f / 60.0f;

float32 mps(float32 kph) { return kph / 3.6f; }

/// Everything the tests want to know about a drive, collected every cycle.
struct Record {
    boolean contact       = false;
    float32 max_decel     = 0.0f;
    float32 max_accel     = 0.0f;
    float32 max_jerk      = 0.0f;      ///< Over 0.1 s, while rolling [m/s³]
    float32 max_lat_accel = 0.0f;
    float32 max_d = -99.0f, min_d = 99.0f;
    int     aeb_cycles    = 0;
    int     brake_phases  = 0;         ///< Times the brake lights came on
    std::set<int>         lanes;       ///< Lanes whose centre was reached
    std::set<Maneuver>    maneuvers;
    std::vector<AdasState> hud_states; ///< In order of appearance
    std::set<std::string> headlines;
    float32 shortest_message = 99.0f;  ///< Non-urgent messages only [s]
    boolean late_aeb_display = false;  ///< AEB active but the display said something else
    boolean bad_trajectory   = false;
    boolean wording_too_long = false;
    boolean numbers_disagree = false;  ///< Distance in the text and beside it differ
};

/// The test track: four lanes, the ego vehicle and whatever the test puts there.
class Track {
public:
    Track(float32 initial_kph, float32 limit_kph) {
        cfg.initial_speed = initial_kph;
        cfg.speed_limit   = limit_kph;
        cfg.run_id        = 1;

        planner.port_scenario_config.connect(cfg_port.slot());
        planner.port_ego_state.connect(vehicle.port_ego_state.slot());
        planner.port_object_list.connect(object_port.slot());
        planner.port_road_geometry.connect(road_port.slot());
        planner.port_road_features.connect(feature_port.slot());
        vehicle.port_scenario_config.connect(cfg_port.slot());
        vehicle.port_control_command.connect(command_port.slot());
        hud.port_scenario_config.connect(cfg_port.slot());
        hud.port_ego_state.connect(vehicle.port_ego_state.slot());
        hud.port_object_list.connect(object_port.slot());
        hud.port_road_features.connect(feature_port.slot());
        hud.port_best_trajectory.connect(planner.port_best_trajectory.slot());

        IComponent* const all[] = { &planner, &vehicle, &hud };
        for (auto* c : all) { c->init(); c->configure(); }
        for (size_t i = 0; i < kMaxRoadSamples; ++i) {
            road.samples[i].s = road.samples[i].y = -120.0f + static_cast<float32>(i) * kRoadSampleStep;
        }
        road.count = kMaxRoadSamples;
    }

    ObjectData& add(int lane, float32 s, float32 speed, ObjectClass type = ObjectClass::CAR) {
        ObjectData o;
        o.id       = static_cast<uint32>(objects.size()) + 1;
        o.class_id = type;
        o.lane     = o.target_lane = lane;
        o.s        = s;
        o.d        = lane >= 0 ? laneCenter(lane) : 0.0f;
        o.speed    = speed;
        o.length   = type == ObjectClass::TRUCK ? 12.0f : type == ObjectClass::PEDESTRIAN ? 0.5f : 4.5f;
        o.width    = type == ObjectClass::TRUCK ? 2.5f  : type == ObjectClass::PEDESTRIAN ? 0.5f : 1.8f;
        o.height   = 1.5f;
        objects.push_back(o);
        return objects.back();
    }

    /// A vehicle on both sides that keeps pace with us: no way out of the lane.
    void escort() {
        escorts_ = true;
        add(1, -1.0f, 0.0f);
        add(3, -1.0f, 0.0f);
    }

    /// Moves an object sideways towards a lane the way traffic does.
    static void steerTo(ObjectData& o, int lane, float32 lateral_speed) {
        o.target_lane = lane;
        const float32 left = laneCenter(lane) - o.d;
        if (std::abs(left) < 0.02f) { o.d = laneCenter(lane); o.lateral_speed = 0.0f; o.lane = lane; o.indicator = 0; return; }
        o.indicator     = left > 0.0f ? 1 : -1;
        o.lateral_speed = std::copysign(std::min(lateral_speed, std::abs(left) / kDt), left);
    }

    void step() {
        cfg.elapsed = time;
        cfg_port.write(cfg);
        vehicle.step(kDt);

        if (script) script(*this);
        for (auto& o : objects) {
            const float32 before = o.speed;
            o.speed = std::max(0.0f, o.speed + o.accel * kDt);
            if (o.speed == 0.0f && o.accel < 0.0f) o.accel = 0.0f;
            o.s += 0.5f * (before + o.speed) * kDt;
            o.d += o.lateral_speed * kDt;
            o.braking = o.accel < -0.7f;
            o.yaw = o.class_id == ObjectClass::PEDESTRIAN || o.lane == -1
                        ? (o.lateral_speed != 0.0f ? std::copysign(1.5708f, o.lateral_speed) : o.yaw)
                        : std::atan2(o.lateral_speed, std::max(o.speed, 5.0f));
        }
        if (escorts_) {
            for (auto& o : objects) {
                if (o.id != objects[0].id && o.id != objects[1].id) continue;
                o.s = ego().world_y - 1.0f;
                o.speed = ego().speed_kph / 3.6f;
            }
        }

        ObjectList list;
        list.is_valid = objects_valid;
        for (auto o : objects) {
            o.y = o.s - ego().world_y;
            o.x = o.d - ego().lane_x;
            if (o.y > -80.0f && o.y < 260.0f && list.count < kMaxObjects) list.objects[list.count++] = o;
        }
        object_port.write(list);
        feature_port.write(features);
        road_port.write(road);

        planner.step(kDt);
        SafePacket<ControlCommand> packet = planner.port_control_command.slot()->read();
        if (corrupt) packet.payload.accel += 1.0f;
        if (!drop) command_port.write(packet);
        hud.step(kDt);

        observe();
        time += kDt;
    }

    void run(float32 seconds) {
        for (int i = 0; i < static_cast<int>(seconds / kDt); ++i) step();
    }

    const EgoState&   ego()        const { return vehicle.port_ego_state.slot()->read(); }
    const Trajectory& trajectory() const { return planner.port_best_trajectory.slot()->read(); }
    const HudState&   display()    const { return hud.port_hud_state.slot()->read(); }
    float32 speed() const { return ego().speed_kph / 3.6f; }
    float32 front() const { return ego().world_y + 0.5f * kEgoLength; }
    float32 gapTo(const ObjectData& o) const { return o.s - 0.5f * o.length - front(); }

    ScenarioConfig cfg;
    RoadFeatures   features;
    RoadGeometry   road;
    std::vector<ObjectData> objects;
    std::function<void(Track&)> script;
    boolean corrupt = false, drop = false, objects_valid = true;
    float32 time = 0.0f;
    Record  record;

private:
    void observe() {
        const EgoState& e = ego();
        Record& r = record;
        r.max_decel = std::max(r.max_decel, -e.accel);
        r.max_accel = std::max(r.max_accel, e.accel);
        r.max_d     = std::max(r.max_d, e.lane_x);
        r.min_d     = std::min(r.min_d, e.lane_x);

        accel_history_.push_back(speed() > 0.3f ? e.accel : 99.0f);
        const size_t n = accel_history_.size();
        if (n > 6 && accel_history_[n - 1] < 50.0f && accel_history_[n - 7] < 50.0f) {
            r.max_jerk = std::max(r.max_jerk, std::abs(accel_history_[n - 1] - accel_history_[n - 7]) / 0.1f);
        }
        if (n > 1) r.max_lat_accel = std::max(r.max_lat_accel, std::abs(e.lateral_speed - last_v_lat_) / kDt);
        last_v_lat_ = e.lateral_speed;
        if (e.braking && !was_braking_) ++r.brake_phases;
        was_braking_ = e.braking;

        for (const auto& o : objects) {
            const float32 c = std::abs(std::cos(o.yaw)), s = std::abs(std::sin(o.yaw));
            const float32 half_s = 0.5f * (o.length * c + o.width * s);
            const float32 half_d = 0.5f * (o.width * c + o.length * s);
            r.contact |= std::abs(o.s - e.world_y) < half_s + 0.5f * kEgoLength &&
                         std::abs(o.d - e.lane_x) < half_d + 0.5f * kEgoWidth;
        }
        for (int l = 0; l < kNumLanes; ++l) if (std::abs(e.lane_x - laneCenter(l)) < 0.2f) r.lanes.insert(l);

        const Trajectory& t = trajectory();
        r.maneuvers.insert(t.maneuver);
        if (t.maneuver == Maneuver::EMERGENCY_BRAKE) ++r.aeb_cycles;
        boolean ok = t.valid && t.point_count == 41 && std::abs(t.points[0].x - e.lane_x) < 0.05f &&
                     std::abs(t.points[0].y) < 0.01f && std::abs(t.points[0].v - speed()) < 0.05f;
        for (size_t i = 1; ok && i < t.point_count; ++i) {
            ok = t.points[i].y >= t.points[i - 1].y && t.points[i].v >= 0.0f && std::isfinite(t.points[i].x);
        }
        r.bad_trajectory |= !ok;

        const HudState& h = display();
        r.headlines.insert(h.headline);
        r.late_aeb_display |= t.maneuver == Maneuver::EMERGENCY_BRAKE && h.state != AdasState::AEB_ACTIVE;
        r.wording_too_long |= h.headline.size() > 26 || h.detail.size() > 45 ||   // "·" takes two bytes
                              h.headline.empty() || h.headline.find('!') != std::string::npos;
        if (h.lead_id != 0 && h.state == AdasState::FOLLOWING && h.detail.find(" m") != std::string::npos) {
            r.numbers_disagree |= std::stoi(h.detail) != h.gap_metres;
        }
        if (r.hud_states.empty() || r.hud_states.back() != h.state || h.headline != last_headline_) {
            const boolean urgent = h.state == AdasState::AEB_ACTIVE || h.state == AdasState::AEB_WARNING ||
                                   h.state == AdasState::SAFE_STOP;
            if (!r.hud_states.empty() && !urgent) r.shortest_message = std::min(r.shortest_message, time - message_since_);
            message_since_ = time;
            r.hud_states.push_back(h.state);
            last_headline_ = h.headline;
        }
    }

    PlannerSWC  planner;
    EgoVehicleSWC vehicle;
    HudSWC      hud;
    SenderPort<ScenarioConfig> cfg_port;
    SenderPort<ObjectList>     object_port;
    SenderPort<RoadFeatures>   feature_port;
    SenderPort<RoadGeometry>   road_port;
    SenderPort<SafePacket<ControlCommand>> command_port;
    boolean escorts_ = false;

    std::vector<float32> accel_history_;
    float32     last_v_lat_    = 0.0f;
    boolean     was_braking_   = false;
    float32     message_since_ = 0.0f;
    std::string last_headline_;
};

boolean showed(const Record& r, AdasState state) {
    return std::find(r.hud_states.begin(), r.hud_states.end(), state) != r.hud_states.end();
}

std::string text(std::initializer_list<std::pair<const char*, float32>> values) {
    std::ostringstream out;
    out.precision(3);
    const char* separator = "";
    for (const auto& v : values) { out << separator << v.first << " " << v.second; separator = ", "; }
    return out.str();
}

} // namespace

// ═══ Following and stopping ════════════════════════════════════════════════

void test_free_drive() {
    TEST("Open road: accelerates to the limit, keeps right, never exceeds it");
    Track t(60.0f, 100.0f);
    t.run(40.0f);
    ASSERT_GE(t.ego().speed_kph, 97.0f);
    ASSERT_LE(t.ego().speed_kph, 100.5f);
    ASSERT_TRUE(t.record.lanes.count(3) == 1);
    ASSERT_LE(std::abs(t.ego().lane_x - laneCenter(3)), 0.05f);
    ASSERT_LE(t.record.max_accel, 2.1f);
    ASSERT_LE(t.record.max_jerk, 3.0f);
    ASSERT_TRUE(!t.record.bad_trajectory && !t.record.wording_too_long && t.record.aeb_cycles == 0);
    ASSERT_TRUE(t.display().state == AdasState::CRUISE && t.display().lead_id == 0);
    PASS(text({ { "final km/h", t.ego().speed_kph }, { "max accel", t.record.max_accel }, { "jerk", t.record.max_jerk } }));
}

void test_standing_car() {
    TEST("120 km/h towards standing cars 250 m ahead");
    Track t(120.0f, 120.0f);
    for (int l = 0; l < kNumLanes; ++l) t.add(l, 250.0f, 0.0f);
    t.run(35.0f);
    const float32 gap = t.gapTo(t.objects[2]);
    ASSERT_TRUE(!t.record.contact);
    ASSERT_LE(t.speed(), 0.01f);
    ASSERT_GE(gap, 2.0f);
    ASSERT_LE(gap, 6.0f);
    ASSERT_LE(t.record.max_decel, 3.0f);
    ASSERT_LE(t.record.max_jerk, 5.0f);         // the cars come into view all of a sudden
    ASSERT_TRUE(t.record.aeb_cycles == 0);
    ASSERT_TRUE(!showed(t.record, AdasState::AEB_WARNING));
    ASSERT_TRUE(t.display().state == AdasState::STOPPING && t.display().lead_id == 3);
    ASSERT_TRUE(!t.record.bad_trajectory && !t.record.wording_too_long);
    PASS(text({ { "gap", gap }, { "max decel", t.record.max_decel }, { "jerk", t.record.max_jerk } }));
}

void test_lead_emergency_stop() {
    TEST("Lead brakes at 8 m/s2 from 80 km/h, 1.8 s ahead");
    Track t(80.0f, 80.0f);
    t.escort();
    t.add(2, 0.5f * (kEgoLength + 4.5f) + 1.8f * mps(80.0f), mps(80.0f));
    float32 min_gap = 99.0f, reaction = -1.0f;
    t.script = [&](Track& w) {
        ObjectData& lead = w.objects[2];
        if (w.time > 3.0f && lead.speed > 0.0f) lead.accel = -8.0f;
        min_gap = std::min(min_gap, w.gapTo(lead));
        if (reaction < 0.0f && w.time > 3.0f && w.ego().accel < -1.0f) reaction = w.time - 3.0f;
    };
    t.run(16.0f);
    ASSERT_TRUE(!t.record.contact);
    ASSERT_GE(min_gap, 1.5f);
    ASSERT_LE(t.speed(), 0.01f);
    ASSERT_TRUE(t.record.aeb_cycles > 0);
    ASSERT_TRUE(showed(t.record, AdasState::AEB_ACTIVE));
    ASSERT_TRUE(t.record.headlines.count("Emergency braking") == 1);
    ASSERT_TRUE(!t.record.late_aeb_display);
    ASSERT_LE(reaction, 0.5f);
    ASSERT_TRUE(!t.record.bad_trajectory && !t.record.wording_too_long);
    ASSERT_LE(t.gapTo(t.objects[2]), 8.0f);
    ASSERT_TRUE(t.display().state == AdasState::STOPPING);
    PASS(text({ { "min gap", min_gap }, { "max decel", t.record.max_decel }, { "reaction s", reaction },
                { "AEB s", static_cast<float32>(t.record.aeb_cycles) * kDt } }));
}

void test_steady_following() {
    TEST("Follows a slower car at a steady time gap without tapping the brake");
    Track t(100.0f, 120.0f);
    t.escort();
    t.add(2, 120.0f, mps(80.0f));
    t.run(30.0f);
    const float32 time_gap = t.gapTo(t.objects[2]) / t.speed();
    ASSERT_LE(std::abs(t.speed() - mps(80.0f)), 0.3f);
    ASSERT_GE(time_gap, 1.4f);
    ASSERT_LE(time_gap, 2.0f);
    ASSERT_LE(t.record.max_decel, 2.0f);
    ASSERT_LE(t.record.max_jerk, 2.7f);
    ASSERT_LE(t.record.brake_phases, 1);
    ASSERT_TRUE(t.record.aeb_cycles == 0);
    ASSERT_TRUE(t.display().state == AdasState::FOLLOWING);
    ASSERT_LE(std::abs(t.display().time_gap - time_gap), 0.05f);
    ASSERT_TRUE(t.display().detail.find(" s behind car") != std::string::npos);
    ASSERT_TRUE(!t.record.numbers_disagree);
    PASS(text({ { "time gap", time_gap }, { "max decel", t.record.max_decel }, { "jerk", t.record.max_jerk } }) +
         ", \"" + t.display().detail + "\"");
}

void test_cut_in() {
    TEST("Car cuts in 9 m ahead and 15 km/h slower");
    Track t(100.0f, 100.0f);
    t.escort();
    // Rides ahead of the left escort, then swerves over
    t.add(1, 0.0f, mps(100.0f));
    float32 min_gap = 99.0f;
    t.script = [&](Track& w) {
        ObjectData& car = w.objects[2];
        if (w.time < 2.0f) { car.s = w.ego().world_y + 13.6f; car.speed = w.speed(); return; }
        if (w.time < 2.02f) car.speed = w.speed() - mps(15.0f);
        Track::steerTo(car, 2, 1.8f);
        min_gap = std::min(min_gap, w.gapTo(car));
    };
    t.run(20.0f);
    ASSERT_TRUE(!t.record.contact);
    ASSERT_GE(min_gap, 1.5f);
    ASSERT_GE(t.gapTo(t.objects[2]) / t.speed(), 1.3f);
    ASSERT_TRUE(!t.record.bad_trajectory && !t.record.wording_too_long);
    PASS(text({ { "min gap", min_gap }, { "max decel", t.record.max_decel },
                { "AEB s", static_cast<float32>(t.record.aeb_cycles) * kDt } }));
}

void test_harmless_cut_in() {
    TEST("Car merges 20 m ahead at our speed: opens the gap gently");
    Track t(100.0f, 100.0f);
    t.escort();
    t.add(1, 24.55f, mps(100.0f));
    t.script = [](Track& w) { if (w.time > 1.0f) Track::steerTo(w.objects[2], 2, 1.0f); };
    t.run(25.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_LE(t.record.max_decel, 1.6f);
    ASSERT_LE(t.record.brake_phases, 1);
    ASSERT_GE(t.gapTo(t.objects[2]) / t.speed(), 1.4f);
    PASS(text({ { "max decel", t.record.max_decel }, { "gap", t.gapTo(t.objects[2]) } }));
}

void test_leader_stops_between_lanes() {
    TEST("Leader starts to turn out, then stops halfway: still an obstacle");
    Track t(40.0f, 50.0f);
    t.escort();
    t.add(2, 45.0f, mps(40.0f));
    float32 min_gap = 99.0f;
    t.script = [&](Track& w) {
        ObjectData& lead = w.objects[2];
        if (w.time > 2.0f) lead.accel = -2.5f;
        lead.target_lane = w.time > 2.0f ? 3 : 2;
        // Sideways only while it rolls
        lead.lateral_speed = w.time > 2.0f && w.time < 3.0f ? 0.8f : 0.0f;
        min_gap = std::min(min_gap, w.gapTo(lead));
    };
    t.run(20.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_GE(min_gap, 3.0f);
    ASSERT_LE(t.record.max_decel, 3.0f);
    PASS(text({ { "min gap", min_gap }, { "max decel", t.record.max_decel } }));
}

void test_stop_and_go() {
    TEST("Stop-and-go queue: no contact, no jitter, prompt restart");
    Track t(15.0f, 50.0f);
    for (int i = 0; i < 4; ++i) {
        for (int l = 0; l < kNumLanes; ++l) t.add(l, 10.0f + 9.0f * static_cast<float32>(i) + (l == 2 ? 0.0f : 2.0f), mps(15.0f));
    }
    float32 min_gap = 99.0f, max_wait = 0.0f, lead_moving = -1.0f;
    int starts = 0, stops = 0;
    boolean standing = false;
    t.script = [&](Track& w) {
        // Every row waits for 8 s out of 20, the wave runs backwards through the queue
        for (size_t i = 0; i < w.objects.size(); ++i) {
            ObjectData& o = w.objects[i];
            const float32 phase = std::fmod(w.time + 20.0f - 1.2f * static_cast<float32>(3 - i / 4), 20.0f);
            const float32 wanted = phase < 12.0f ? mps(18.0f) : 0.0f;
            o.accel = std::clamp(2.0f * (wanted - o.speed), -2.0f, 1.2f);
        }
        const ObjectData& lead = w.objects[2];
        min_gap = std::min(min_gap, w.gapTo(lead));
        const boolean now_standing = w.speed() < 0.05f;
        if (now_standing && !standing) ++stops;
        if (!now_standing && standing) { ++starts; if (lead_moving >= 0.0f) max_wait = std::max(max_wait, w.time - lead_moving); }
        standing = now_standing;
        if (lead.speed < 0.05f) lead_moving = -1.0f;
        else if (lead_moving < 0.0f) lead_moving = w.time;
    };
    t.run(100.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_GE(min_gap, 2.0f);
    ASSERT_GE(stops, 4);
    ASSERT_LE(stops, 5);
    ASSERT_LE(max_wait, 2.0f);
    ASSERT_LE(t.record.max_decel, 3.0f);
    ASSERT_LE(t.record.max_jerk, 4.0f);
    ASSERT_TRUE(t.record.lanes.size() == 1);
    ASSERT_TRUE(t.record.maneuvers.size() == 1);
    ASSERT_GE(t.record.shortest_message, 0.5f);
    PASS(text({ { "min gap", min_gap }, { "stops", static_cast<float32>(stops) }, { "restart after", max_wait },
                { "max decel", t.record.max_decel }, { "jerk", t.record.max_jerk } }));
}

void test_wide_neighbours() {
    TEST("Trucks alongside in both lanes trigger nothing");
    Track t(80.0f, 80.0f);
    for (int i = 0; i < 5; ++i) {
        t.add(1, -20.0f + 25.0f * static_cast<float32>(i), mps(70.0f), ObjectClass::TRUCK);
        t.add(3, -10.0f + 25.0f * static_cast<float32>(i), mps(60.0f), ObjectClass::TRUCK);
    }
    t.run(15.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_LE(t.record.max_decel, 0.3f);
    ASSERT_GE(t.ego().speed_kph, 79.0f);
    ASSERT_TRUE(!showed(t.record, AdasState::AEB_WARNING));
    PASS(text({ { "max decel", t.record.max_decel } }));
}

// ═══ Lane changes ══════════════════════════════════════════════════════════

void test_overtake() {
    TEST("Slow truck: overtakes on the left, returns to the right");
    Track t(100.0f, 120.0f);
    t.add(2, 180.0f, mps(60.0f), ObjectClass::TRUCK);
    t.add(3, 175.0f, mps(60.0f), ObjectClass::TRUCK);
    float32 passed_at = -1.0f, min_speed = 99.0f, indicator_lead = -1.0f, indicator_on = -1.0f;
    t.script = [&](Track& w) {
        if (passed_at < 0.0f && w.ego().world_y > w.objects[0].s + 10.0f) passed_at = w.time;
        min_speed = std::min(min_speed, w.speed());
        if (indicator_on < 0.0f && w.ego().indicator == -1) indicator_on = w.time;
        if (indicator_lead < 0.0f && std::abs(w.ego().lane_x - laneCenter(2)) > 0.1f && indicator_on > 0.0f) indicator_lead = w.time - indicator_on;
    };
    t.run(45.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_TRUE(passed_at > 0.0f);
    ASSERT_TRUE(t.record.lanes.count(1) == 1 && t.record.lanes.count(0) == 0);
    ASSERT_LE(std::abs(t.ego().lane_x - laneCenter(3)), 0.1f);
    ASSERT_GE(min_speed, mps(90.0f));
    ASSERT_GE(indicator_lead, 0.8f);
    ASSERT_LE(t.record.max_lat_accel, 1.5f);
    ASSERT_GE(t.record.min_d, laneCenter(1) - 0.25f);
    ASSERT_LE(t.record.max_d, laneCenter(3) + 0.25f);
    ASSERT_TRUE(t.record.headlines.count("Changing lane left") == 1 && t.record.headlines.count("Moving back right") == 1);
    ASSERT_TRUE(!t.record.bad_trajectory && !t.record.wording_too_long);
    PASS(text({ { "passed after", passed_at }, { "min km/h", min_speed * 3.6f }, { "lat accel", t.record.max_lat_accel },
                { "overshoot", std::max(laneCenter(1) - t.record.min_d, t.record.max_d - laneCenter(3)) },
                { "indicator lead", indicator_lead } }));
}

void test_waits_for_the_left() {
    TEST("Slow truck, left lane busy for 5 s: waits for it instead of passing on the right");
    Track t(100.0f, 120.0f);
    t.add(2, 80.0f, mps(70.0f), ObjectClass::TRUCK);
    t.add(1, 0.0f, 0.0f);
    float32 passed_at = -1.0f, d_then = 99.0f, last_y = -1.0f;
    t.script = [&](Track& w) {
        ObjectData& other = w.objects[1];
        if (w.time < 5.0f) { other.s = w.ego().world_y - 4.0f; other.speed = w.speed(); }
        else               { other.accel = other.speed > mps(50.0f) ? -2.0f : 0.0f; }
        const float32 y = w.ego().world_y - w.objects[0].s;
        if (last_y < 0.0f && y >= 0.0f) { passed_at = w.time; d_then = w.ego().lane_x; }
        last_y = y;
    };
    t.run(40.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_TRUE(passed_at > 5.0f);
    ASSERT_LE(d_then, laneCenter(1) + 0.5f);
    ASSERT_TRUE(t.record.headlines.count("Changing lane right") == 0);
    PASS(text({ { "passed after", passed_at }, { "at d", d_then } }));
}

void test_signal_is_readable() {
    TEST("Gap closes just after the indicator came on: blinks once, stays in its lane");
    Track t(100.0f, 120.0f);
    t.add(2, 80.0f, mps(70.0f), ObjectClass::TRUCK);
    while (t.ego().indicator == 0 && t.time < 20.0f) t.step();
    ASSERT_TRUE(t.ego().indicator == -1);
    t.add(1, t.ego().world_y - 4.0f, t.speed());
    const float32 from = t.time;
    while (t.ego().indicator != 0 && t.time < from + 5.0f) t.step();
    const float32 signalled = t.time - from;
    ASSERT_GE(signalled, 0.5f);
    ASSERT_LE(signalled, 1.0f);
    ASSERT_LE(std::abs(t.ego().lane_x - laneCenter(2)), 0.05f);
    PASS(text({ { "indicator on for", signalled } }));
}

void test_no_change_at_junction() {
    TEST("Slow leader just before a green junction: overtakes behind it, not in front");
    Track t(50.0f, 50.0f);
    t.features.intersections[0] = { 85.0f, TrafficLightState::GREEN, 60.0f };
    t.features.intersection_count = 1;
    t.add(2, 45.0f, mps(35.0f));
    t.add(3, 40.0f, mps(35.0f));
    float32 change_from = -1.0f;
    t.script = [&](Track& w) {
        if (change_from < 0.0f && w.trajectory().maneuver != Maneuver::KEEP_LANE) change_from = w.ego().world_y;
    };
    t.run(40.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_GE(change_from, 85.0f + 20.0f);          // where the crossing road ends
    PASS(text({ { "changes lanes at", change_from } }));
}

void test_no_pointless_changes() {
    TEST("Does not tuck in behind a slower car only to pull out again");
    {
        Track t(120.0f, 120.0f);
        t.add(3, 170.0f, mps(104.0f));
        int     lane = 2, changes = 0;
        float32 passed_at = -1.0f;
        t.script = [&](Track& w) {
            if (passed_at < 0.0f && w.ego().world_y > w.objects[0].s) passed_at = w.time;
            for (int l = 0; l < kNumLanes; ++l) {
                if (l == lane || std::abs(w.ego().lane_x - laneCenter(l)) > 0.3f) continue;
                lane = l;
                ++changes;
            }
        };
        t.run(60.0f);
        ASSERT_TRUE(!t.record.contact);
        ASSERT_TRUE(passed_at > 0.0f);
        ASSERT_TRUE(changes == 1 && lane == 3);
        PASS(text({ { "passed after", passed_at }, { "lane changes", static_cast<float32>(changes) } }));
    }
    TEST("Does not overtake a leader that is already leaving the lane");
    {
        Track t(115.0f, 120.0f);
        t.add(2, 80.0f, mps(105.0f));
        t.script = [&](Track& w) {
            // Indicates for 1.5 s, then moves over
            if (w.time > 1.0f) Track::steerTo(w.objects[0], 3, w.time > 2.5f ? 1.0f : 0.0f);
        };
        t.run(15.0f);
        ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
        ASSERT_TRUE(!showed(t.record, AdasState::LANE_CHANGE_LEFT));
        ASSERT_LE(std::abs(t.ego().lane_x - laneCenter(2)), 0.1f);
        PASS(text({ { "final km/h", t.speed() * 3.6f } }));
    }
}

/// A slow leader makes a lane change attractive; `other` must prevent it.
void expectNoChange(const char* name, float32 offset, float32 extra_kph) {
    TEST(name);
    Track t(100.0f, 120.0f);
    t.add(2, 70.0f, mps(70.0f));
    t.add(1, offset, 0.0f);
    t.add(3, offset, 0.0f);
    float32 changed_at = -1.0f;
    t.script = [&](Track& w) {
        for (size_t i = 1; i < 3; ++i) {
            ObjectData& o = w.objects[i];
            if (extra_kph == 0.0f) { o.s = w.ego().world_y + offset; o.speed = w.speed(); }
            else                   { o.speed = w.speed() + mps(extra_kph); }
        }
        if (changed_at < 0.0f && std::abs(w.ego().lane_x - laneCenter(2)) > 0.3f) changed_at = w.time;
    };
    t.run(extra_kph == 0.0f ? 20.0f : 60.0f / mps(extra_kph) - 0.5f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_TRUE(changed_at < 0.0f);
    PASS(text({ { "km/h behind leader", t.ego().speed_kph } }));
}

void test_blocked_lane_changes() {
    expectNoChange("No lane change: car alongside, slightly ahead",  3.5f, 0.0f);
    expectNoChange("No lane change: car alongside, slightly behind", -4.0f, 0.0f);
    expectNoChange("No lane change: car just ahead of the front bumper", 6.0f, 0.0f);
    expectNoChange("No lane change: car approaching fast from behind", -60.0f, 45.0f);
}

void test_abort() {
    TEST("Target lane fills from the far side mid-change: aborts, no contact");
    Track t(100.0f, 120.0f);
    t.add(2, 110.0f, mps(65.0f), ObjectClass::TRUCK);
    t.add(3, 105.0f, mps(65.0f), ObjectClass::TRUCK);
    t.add(0, 0.0f, 0.0f);
    boolean intruding = false;
    float32 furthest = 99.0f, back_at = -1.0f;
    t.script = [&](Track& w) {
        ObjectData& other = w.objects[2];
        if (!intruding) {
            other.s = w.ego().world_y - 35.0f;       // far enough back not to matter
            other.speed = w.speed();
            if (w.ego().lane_x < laneCenter(2) - 0.4f) {
                intruding = true;
                other.s = w.ego().world_y + 2.0f;    // appears level with us in the leftmost lane
            }
        } else {
            other.s = w.ego().world_y + 2.0f;
            other.speed = w.speed();
            Track::steerTo(other, 1, 1.0f);
        }
        if (intruding && back_at < 0.0f) furthest = std::min(furthest, w.ego().lane_x);
        if (intruding && back_at < 0.0f && w.ego().lane_x > laneCenter(2) - 0.15f) back_at = w.time;
    };
    t.run(14.0f);
    ASSERT_TRUE(intruding);
    ASSERT_TRUE(!t.record.contact);
    ASSERT_TRUE(back_at > 0.0f);
    ASSERT_GE(furthest, laneCenter(2) - 0.6f * kLaneWidth);
    ASSERT_LE(t.record.max_lat_accel, 2.8f);
    ASSERT_LE(std::abs(t.ego().lane_x - laneCenter(2)), 0.1f);
    PASS(text({ { "turned back at", laneCenter(2) - furthest }, { "lat accel", t.record.max_lat_accel } }));
}

void test_brake_during_change() {
    TEST("Obstacle appears in the new lane when we are half over: AEB takes precedence");
    Track t(90.0f, 100.0f);
    t.add(2, 60.0f, mps(60.0f));
    t.add(3, 55.0f, mps(60.0f));
    boolean blocked = false;
    float32 d_then = 0.0f;
    t.script = [&](Track& w) {
        if (blocked || w.ego().lane_x > laneCenter(2) - 0.7f * kLaneWidth) return;
        blocked = true;
        d_then  = w.ego().lane_x;
        w.add(1, w.ego().world_y + 45.0f, 0.0f);
    };
    t.run(14.0f);
    ASSERT_TRUE(blocked);
    ASSERT_TRUE(!t.record.contact);
    ASSERT_TRUE(t.record.aeb_cycles > 0);
    ASSERT_TRUE(t.record.maneuvers.count(Maneuver::LANE_CHANGE_LEFT) == 1);
    ASSERT_TRUE(showed(t.record, AdasState::AEB_ACTIVE));
    ASSERT_TRUE(!t.record.bad_trajectory);
    PASS(text({ { "d at that moment", d_then }, { "max decel", t.record.max_decel },
                { "AEB s", static_cast<float32>(t.record.aeb_cycles) * kDt } }));
}

void test_leftmost_lane() {
    TEST("Lane 0 is only used when everything else is blocked");
    Track t(100.0f, 120.0f);
    for (int l = 1; l <= 3; ++l) t.add(l, 90.0f + 3.0f * static_cast<float32>(l), mps(50.0f), ObjectClass::TRUCK);
    t.run(40.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_TRUE(t.record.lanes.count(0) == 1);
    ASSERT_GE(t.ego().world_y, t.objects[0].s + 20.0f);
    ASSERT_GE(t.ego().lane_x, laneCenter(2) - 0.1f);
    PASS(text({ { "final d", t.ego().lane_x } }));
}

void test_merging_vehicle() {
    TEST("Ramp vehicle merging into our lane gets room");
    Track t(90.0f, 90.0f);
    t.features.ramps[0] = { 200.0f, 420.0f };
    // We are in lane 3, lane 2 next to us is occupied, so moving over is not an option
    boolean placed = false;
    float32 min_gap = 99.0f;
    t.script = [&](Track& w) {
        if (!placed && w.time > 12.0f) {
            placed = true;
            w.features.ramps[0] = { w.ego().world_y + 40.0f, w.ego().world_y + 300.0f };
            w.add(2, w.ego().world_y - 1.0f, w.speed());
            ObjectData& car = w.add(kRampLane, w.ego().world_y + 8.0f, mps(80.0f));
            car.target_lane = 3;
        }
        if (!placed) return;
        w.objects[0].s = w.ego().world_y - 1.0f;
        w.objects[0].speed = w.speed();
        ObjectData& car = w.objects[1];
        if (w.time > 15.0f) Track::steerTo(car, 3, 1.0f);
        if (car.d < 7.0f) min_gap = std::min(min_gap, w.gapTo(car));
    };
    t.features.ramp_count = 0;
    t.run(12.0f);
    ASSERT_TRUE(t.record.lanes.count(3) == 1);
    t.features.ramp_count = 1;
    t.run(20.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_GE(min_gap, 3.0f);
    ASSERT_LE(t.record.max_decel, 3.0f);
    PASS(text({ { "gap when merged", min_gap }, { "max decel", t.record.max_decel } }));
}

// ═══ Lights, crossings, bends ══════════════════════════════════════════════

void test_red_light() {
    TEST("Red light: stops before the line, drives on at green");
    Track t(50.0f, 50.0f);
    t.features.intersections[0] = { 200.0f, TrafficLightState::RED, 30.0f };
    t.features.intersection_count = 1;
    boolean late_change = false;
    t.script = [&](Track& w) {
        late_change |= w.front() > 150.0f && w.trajectory().maneuver != Maneuver::KEEP_LANE;
    };
    t.run(25.0f);
    const float32 dist = 200.0f - t.front();
    ASSERT_LE(t.speed(), 0.01f);
    ASSERT_GE(dist, 0.0f);
    ASSERT_LE(dist, 4.0f);
    ASSERT_LE(t.record.max_decel, 3.0f);
    ASSERT_LE(t.record.max_jerk, 4.0f);
    ASSERT_LE(t.record.brake_phases, 1);
    ASSERT_TRUE(!late_change);
    ASSERT_TRUE(t.display().state == AdasState::STOPPING);
    ASSERT_TRUE(t.record.headlines.count("Stopping for red light") == 1);
    t.features.intersections[0].state = TrafficLightState::GREEN;
    t.run(1.5f);
    ASSERT_GE(t.speed(), 0.8f);
    t.run(10.0f);
    ASSERT_GE(t.ego().speed_kph, 40.0f);
    ASSERT_TRUE(t.record.aeb_cycles == 0 && !t.record.bad_trajectory && !t.record.wording_too_long);
    PASS(text({ { "bumper to line", dist }, { "max decel", t.record.max_decel }, { "jerk", t.record.max_jerk } }));
}

void yellowCase(const char* name, float32 distance, boolean expect_stop) {
    TEST(name);
    Track t(50.0f, 50.0f);
    t.features.intersection_count = 1;
    const float32 line = 150.0f;
    float32 yellow_at = -1.0f;
    boolean ran_red = false;
    t.script = [&](Track& w) {
        if (yellow_at < 0.0f && line - w.front() < distance) yellow_at = w.time;
        const float32 since = w.time - yellow_at;
        Intersection& x = w.features.intersections[0];
        x = { line, TrafficLightState::GREEN, 5.0f };
        if (yellow_at >= 0.0f && since < 3.0f) x = { line, TrafficLightState::YELLOW, 3.0f - since };
        else if (yellow_at >= 0.0f)            x = { line, TrafficLightState::RED, 10.0f };
        const boolean over = w.front() > line;
        ran_red |= x.state == TrafficLightState::RED && over && w.front() - line < 1.0f && w.speed() > 0.5f;
    };
    t.run(20.0f);
    const float32 dist = line - t.front();
    ASSERT_TRUE(!ran_red);
    ASSERT_TRUE(t.record.aeb_cycles == 0);
    ASSERT_LE(t.record.max_decel, expect_stop ? 3.6f : 0.5f);
    if (expect_stop) {
        ASSERT_LE(t.speed(), 0.01f);
        ASSERT_GE(dist, 0.0f);
        ASSERT_LE(dist, 4.0f);
    } else {
        ASSERT_LE(dist, -50.0f);
    }
    PASS(text({ { "max decel", t.record.max_decel }, { "bumper to line", dist } }));
}

void test_light_cycles() {
    TEST("Light that changed while far away is judged afresh when we get there");
    Track t(50.0f, 50.0f);
    t.features.intersection_count = 1;
    const float32 line = 250.0f;
    float32 yellow_at = -1.0f;
    boolean over_at_red = false;
    t.script = [&](Track& w) {
        Intersection& x = w.features.intersections[0];
        x = { line, TrafficLightState::GREEN, 5.0f };
        if (w.time > 1.0f && w.time < 4.0f) x = { line, TrafficLightState::YELLOW, 4.0f - w.time };
        if (w.time >= 4.0f && w.time < 8.0f) x = { line, TrafficLightState::RED, 8.0f - w.time };
        if (yellow_at < 0.0f && line - w.front() < 15.0f) yellow_at = w.time;
        if (yellow_at >= 0.0f) {
            const float32 left = 3.0f - (w.time - yellow_at);
            x = { line, left > 0.0f ? TrafficLightState::YELLOW : TrafficLightState::RED, std::max(left, 0.0f) };
            over_at_red |= left <= 0.0f && w.front() > line && w.front() < line + 1.0f;
        }
    };
    t.run(30.0f);
    ASSERT_TRUE(yellow_at > 8.0f);
    ASSERT_TRUE(!over_at_red);
    ASSERT_GE(t.front(), line + 50.0f);
    ASSERT_LE(t.record.max_decel, 0.5f);
    PASS(text({ { "max decel", t.record.max_decel } }));
}

void test_yellow() {
    yellowCase("Yellow with room to stop: stops",        45.0f, true);
    yellowCase("Yellow too close to stop: clears the junction", 24.0f, false);
}

void test_blocked_junction() {
    TEST("Green, but the exit is blocked: waits before the junction");
    Track t(40.0f, 50.0f);
    t.features.intersections[0] = { 150.0f, TrafficLightState::GREEN, 30.0f };
    t.features.intersection_count = 1;
    for (int l = 0; l < kNumLanes; ++l) t.add(l, 150.0f + 22.0f, 0.0f);
    t.run(25.0f);
    const float32 dist = 150.0f - t.front();
    ASSERT_LE(t.speed(), 0.01f);
    ASSERT_GE(dist, 0.0f);
    ASSERT_LE(dist, 4.0f);
    t.features.intersections[0].state = TrafficLightState::YELLOW;
    t.run(1.5f);
    ASSERT_TRUE(t.display().headline == "Waiting at traffic light");
    t.features.intersections[0].state = TrafficLightState::RED;
    t.run(1.5f);
    ASSERT_TRUE(t.display().headline == "Waiting at red light");
    PASS(text({ { "bumper to line", dist } }));
}

void test_crosswalk() {
    TEST("Occupied crosswalk: yields, then drives on");
    Track t(40.0f, 50.0f);
    t.features.crosswalks[0] = { 120.0f, true };
    t.features.crosswalk_count = 1;
    ObjectData& person = t.add(-1, 120.0f, 0.0f, ObjectClass::PEDESTRIAN);
    person.d = -8.0f;
    t.script = [](Track& w) {
        ObjectData& p = w.objects[0];
        if (w.time > 6.0f) p.lateral_speed = p.d < 8.0f ? 1.4f : 0.0f;
        w.features.crosswalks[0].occupied = p.d < 7.3f;
    };
    t.run(15.0f);
    const float32 dist = 118.0f - t.front();
    ASSERT_LE(t.speed(), 0.01f);
    ASSERT_GE(dist, 2.0f);
    ASSERT_LE(dist, 6.0f);
    ASSERT_LE(t.record.max_decel, 3.0f);
    ASSERT_TRUE(t.record.headlines.count("Yielding to pedestrians") == 1);
    t.run(12.0f);
    ASSERT_GE(t.ego().speed_kph, 25.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0 && !t.record.wording_too_long);
    PASS(text({ { "bumper to zebra", dist }, { "max decel", t.record.max_decel } }));
}

void test_pedestrian_steps_out() {
    TEST("Pedestrian steps out 25 m ahead at 50 km/h, no crossing");
    Track t(50.0f, 50.0f);
    t.escort();
    ObjectData& person = t.add(-1, 200.0f, 0.0f, ObjectClass::PEDESTRIAN);
    person.d = 4.3f;                       // hidden between parked cars at the edge of our lane
    float32 min_gap = 99.0f;
    boolean walking = false;
    t.script = [&](Track& w) {
        ObjectData& p = w.objects[2];
        walking = walking || w.gapTo(p) < 25.0f;
        if (walking) p.lateral_speed = -1.6f;
        if (std::abs(p.d - w.ego().lane_x) < 1.2f) min_gap = std::min(min_gap, w.gapTo(p));
    };
    t.run(25.0f);
    ASSERT_TRUE(!t.record.contact);
    ASSERT_GE(min_gap, 0.8f);
    ASSERT_GE(t.ego().world_y, 210.0f);    // and drives on once the way is free
    ASSERT_TRUE(showed(t.record, AdasState::AEB_ACTIVE));
    ASSERT_TRUE(!t.record.bad_trajectory && !t.record.wording_too_long);
    PASS(text({ { "min gap", min_gap }, { "max decel", t.record.max_decel } }));
}

void test_crossing_vehicle() {
    TEST("Late crossing vehicle in the junction: waits, then goes");
    float32 slowest = 99.0f;
    boolean on_its_path = false;
    Track t(0.0f, 50.0f);
    t.features.intersections[0] = { 5.0f, TrafficLightState::GREEN, 20.0f };
    t.features.intersection_count = 1;
    ObjectData& car = t.add(-1, 18.0f, 0.0f);
    car.d   = -20.0f;
    car.yaw = 1.5708f;
    car.lateral_speed = 5.0f;
    t.script = [&](Track& w) {
        if (w.time > 2.5f) slowest = std::min(slowest, w.speed());     // by then we have set off
        on_its_path |= w.objects[0].d < 3.0f && w.front() > 17.0f;
    };
    t.run(12.0f);
    ASSERT_TRUE(!t.record.contact && t.record.aeb_cycles == 0);
    ASSERT_TRUE(t.record.headlines.count("Yielding to traffic") == 1);
    ASSERT_LE(slowest, 1.5f);
    ASSERT_TRUE(!on_its_path);
    ASSERT_GE(t.ego().world_y, 40.0f);
    PASS(text({ { "slowest", slowest }, { "s after 12 s", t.ego().world_y } }));
}

void test_crossing_traffic_is_no_lead() {
    TEST("Red light: a car on the crossing road is not shown as the vehicle ahead");
    Track t(50.0f, 50.0f);
    t.features.intersections[0] = { 150.0f, TrafficLightState::RED, 60.0f };
    t.features.intersection_count = 1;
    ObjectData& crossing = t.add(-1, 163.0f, 0.0f);
    crossing.d   = -40.0f;
    crossing.yaw = 1.5708f;
    boolean shown = false;
    t.script = [&](Track& w) {
        w.objects[0].lateral_speed = w.time > 6.0f ? 4.0f : 0.0f;
        shown |= w.display().lead_id != 0;
    };
    t.run(25.0f);
    ASSERT_LE(t.speed(), 0.01f);
    ASSERT_TRUE(!shown);

    // With a car in front of us at the light it is that one, whoever passes behind
    const ObjectData ahead = t.add(nearestLane(t.ego().lane_x), t.front() + 7.0f, 0.0f);
    t.objects[0].d = -20.0f;
    t.run(8.0f);
    ASSERT_TRUE(t.display().lead_id == ahead.id);
    PASS(text({ { "bumper to line", 150.0f - t.front() } }));
}

void test_bend_speed() {
    TEST("Slows before a bend, lateral acceleration stays comfortable");
    Track t(100.0f, 100.0f);
    const auto curvature = [](float32 s) {
        const float32 in  = std::clamp((s - 300.0f) / 60.0f, 0.0f, 1.0f);
        const float32 out = std::clamp((600.0f - s) / 60.0f, 0.0f, 1.0f);
        return 0.006f * std::min(in, out);         // 167 m radius
    };
    float32 max_bend_accel = 0.0f, entry_speed = 0.0f;
    t.script = [&](Track& w) {
        for (size_t i = 0; i < kMaxRoadSamples; ++i) {
            RoadSample& r = w.road.samples[i];
            r.s = std::floor(w.ego().world_y / kRoadSampleStep) * kRoadSampleStep - 120.0f +
                  static_cast<float32>(i) * kRoadSampleStep;
            r.curvature = curvature(r.s);
        }
        max_bend_accel = std::max(max_bend_accel, w.speed() * w.speed() * curvature(w.ego().world_y));
        if (w.ego().world_y < 360.0f) entry_speed = w.speed();
    };
    t.run(45.0f);
    ASSERT_LE(max_bend_accel, 2.2f);
    ASSERT_GE(max_bend_accel, 1.7f);
    ASSERT_LE(entry_speed, 19.2f);
    ASSERT_LE(t.record.max_decel, 1.8f);
    ASSERT_LE(t.record.max_jerk, 2.8f);
    ASSERT_GE(t.ego().speed_kph, 90.0f);
    ASSERT_TRUE(t.record.headlines.count("Slowing for bend") == 1);
    PASS(text({ { "lateral accel", max_bend_accel }, { "entry km/h", entry_speed * 3.6f }, { "max decel", t.record.max_decel } }));
}

// ═══ Robustness ════════════════════════════════════════════════════════════

void test_lost_commands() {
    for (const boolean corrupt : { true, false }) {
        TEST((corrupt ? "Corrupted packets lead to a safe stop, and recovery" : "Missing packets lead to a safe stop, and recovery"));
        Logger::setGlobalLevel(LogLevel::FATAL);
        Track t(60.0f, 80.0f);
        t.run(3.0f);
        ASSERT_GE(t.ego().accel, 0.5f);             // the last command that gets through is to accelerate
        (corrupt ? t.corrupt : t.drop) = true;
        t.run(12.0f);
        ASSERT_TRUE(t.ego().safe_stop);
        ASSERT_LE(t.speed(), 0.01f);
        ASSERT_TRUE(t.ego().braking);
        ASSERT_TRUE(t.display().state == AdasState::SAFE_STOP);
        ASSERT_LE(t.record.max_decel, 3.6f);
        (corrupt ? t.corrupt : t.drop) = false;
        t.run(20.0f);
        ASSERT_TRUE(!t.ego().safe_stop);
        ASSERT_GE(t.ego().speed_kph, 60.0f);
        ASSERT_TRUE(!t.record.bad_trajectory && !t.record.wording_too_long);
        PASS(text({ { "km/h after recovery", t.ego().speed_kph } }));
        Logger::setGlobalLevel(LogLevel::ERROR);
    }
}

void test_unreliable_link() {
    TEST("Every other 8 commands lost: a safe stop lasts until the vehicle stands");
    Logger::setGlobalLevel(LogLevel::FATAL);
    Track t(100.0f, 100.0f);
    t.run(2.0f);
    int     cycle = 0, stops = 0;
    boolean stopping = false;
    float32 last_speed = 99.0f;
    boolean sped_up = false;
    t.script = [&](Track& w) {
        w.drop = cycle++ % 16 < 8;
        if (w.ego().safe_stop && !stopping) ++stops;
        stopping = w.ego().safe_stop;
        if (stopping) sped_up |= w.speed() > last_speed + 0.02f;
        last_speed = w.speed();
    };
    while (t.time < 12.0f && t.speed() > 0.1f) t.step();
    const float32 standing_after = t.time - 2.0f;
    ASSERT_LE(standing_after, 10.0f);
    ASSERT_TRUE(stops == 1 && !sped_up);
    t.script = nullptr;
    t.drop   = false;
    t.run(20.0f);
    ASSERT_TRUE(!t.ego().safe_stop);
    ASSERT_GE(t.ego().speed_kph, 60.0f);
    PASS(text({ { "standing after", standing_after } }));
    Logger::setGlobalLevel(LogLevel::ERROR);
}

void test_lost_commands_in_lane_change() {
    TEST("Commands lost halfway through a lane change: ends up in the middle of a lane");
    Logger::setGlobalLevel(LogLevel::FATAL);
    float32 worst = 0.0f;
    for (const int cycles : { 5, 9, 60, 900 }) {
        for (const float32 moved : { 0.4f, 0.9f, 1.7f, 2.6f }) {
            Track t(100.0f, 120.0f);
            t.add(2, 110.0f, mps(65.0f), ObjectClass::TRUCK);
            t.add(3, 105.0f, mps(65.0f), ObjectClass::TRUCK);
            t.run(1.0f);
            while (t.ego().lane_x > laneCenter(2) - moved && t.time < 20.0f) t.step();
            ASSERT_LE(t.time, 19.0f);
            t.drop = true;
            for (int i = 0; i < cycles; ++i) t.step();
            t.drop = false;
            t.objects.clear();                      // nothing left to change lanes for
            t.cfg.speed_limit = 40.0f;              // and too slow to do so
            t.run(35.0f);
            const float32 off = std::abs(t.ego().lane_x - laneCenter(nearestLane(t.ego().lane_x)));
            worst = std::max(worst, off);
            ASSERT_LE(off, 0.1f);
            ASSERT_TRUE(!t.ego().safe_stop && t.speed() > 5.0f);
        }
    }
    PASS(text({ { "furthest from a lane centre", worst } }));
    Logger::setGlobalLevel(LogLevel::ERROR);
}

void test_lost_commands_in_emergency() {
    TEST("Commands lost during an emergency brake: does not brake any softer");
    Logger::setGlobalLevel(LogLevel::FATAL);
    float32 min_gap = 99.0f;
    for (const float32 after : { 0.1f, 0.3f, 0.5f, 0.8f }) {
        Track t(80.0f, 80.0f);
        t.escort();
        t.run(1.0f);
        t.add(2, t.front() + 45.0f, 0.0f);
        while (t.trajectory().maneuver != Maneuver::EMERGENCY_BRAKE && t.time < 5.0f) t.step();
        t.run(after);
        t.drop = true;
        t.run(10.0f);
        ASSERT_TRUE(!t.record.contact);
        ASSERT_TRUE(t.ego().safe_stop);
        ASSERT_LE(t.speed(), 0.01f);
        min_gap = std::min(min_gap, t.gapTo(t.objects[2]));
    }
    PASS(text({ { "min gap", min_gap } }));
    Logger::setGlobalLevel(LogLevel::ERROR);
}

void test_no_object_data() {
    TEST("Invalid object list: brakes to a stop in its lane");
    {
        Track t(60.0f, 80.0f);
        t.objects_valid = false;
        t.run(12.0f);
        ASSERT_LE(t.speed(), 0.01f);
        ASSERT_LE(t.record.max_decel, 3.0f);
        ASSERT_TRUE(t.record.lanes.size() == 1 && !t.record.bad_trajectory);
        PASS(text({ { "max decel", t.record.max_decel } }));
    }
    TEST("Object list becomes invalid while signalling: stays in its lane as well");
    {
        float32 max_decel = 0.0f;
        for (const float32 after : { 0.0f, 0.3f, 0.6f }) {
            Track t(100.0f, 100.0f);
            while (t.ego().indicator == 0 && t.time < 20.0f) t.step();
            ASSERT_LE(t.time, 19.0f);
            t.run(after);
            t.objects_valid = false;
            t.run(2.0f);
            ASSERT_TRUE(t.display().detail == "No object data");
            t.run(15.0f);
            ASSERT_LE(t.speed(), 0.01f);
            ASSERT_LE(std::abs(t.ego().lane_x - laneCenter(2)), 0.1f);
            max_decel = std::max(max_decel, t.record.max_decel);
        }
        ASSERT_LE(max_decel, 3.0f);
        PASS(text({ { "max decel", max_decel } }));
    }
}

void test_run_reset() {
    TEST("New run in the middle of a lane change starts from scratch");
    Track t(100.0f, 120.0f);
    t.run(3.0f);
    while (std::abs(t.ego().lane_x - laneCenter(2)) < 1.0f && t.time < 20.0f) t.step();
    ASSERT_LE(t.time, 19.0f);
    t.objects.clear();
    ++t.cfg.run_id;
    t.step();
    ASSERT_TRUE(t.trajectory().maneuver == Maneuver::KEEP_LANE && t.trajectory().target_lane == kEgoDefaultLane);
    ASSERT_LE(std::abs(t.ego().lane_x - laneCenter(2)), 0.001f);
    ASSERT_TRUE(t.ego().world_y == 0.0f);
    ASSERT_TRUE(t.display().state == AdasState::CRUISE);
    // The old target lane must not pull the vehicle away
    float32 drift = 0.0f;
    for (int i = 0; i < 90; ++i) { t.step(); drift = std::max(drift, std::abs(t.ego().lane_x - laneCenter(2))); }
    ASSERT_LE(drift, 0.02f);
    ASSERT_TRUE(!t.ego().safe_stop);
    PASS(text({ { "drift", drift } }));
}

void test_run_reset_from_alarm() {
    TEST("New run during an emergency brake, a safe stop or a yellow light starts from scratch as well");
    Logger::setGlobalLevel(LogLevel::FATAL);
    enum Situation { EMERGENCY, SAFE_STOP, YELLOW };
    float32 slowest = 999.0f;
    for (const Situation situation : { EMERGENCY, SAFE_STOP, YELLOW }) {
        const boolean yellow = situation == YELLOW;
        Track t(50.0f, 50.0f);
        t.escort();
        const Intersection light = { 48.0f, TrafficLightState::YELLOW, 3.0f };
        if (yellow) {
            t.run(1.8f);                               // too close by now: decides to drive on
            t.features.intersections[0]  = light;
            t.features.intersection_count = 1;
        } else if (situation == EMERGENCY) {
            t.run(1.0f);
            t.add(2, t.front() + 14.0f, 0.0f);
        } else {
            t.run(1.0f);
            t.drop = true;
        }
        t.run(0.5f);
        ASSERT_TRUE((t.trajectory().maneuver == Maneuver::EMERGENCY_BRAKE) == (situation == EMERGENCY));
        ASSERT_TRUE(t.ego().safe_stop == (situation == SAFE_STOP));

        t.drop = false;
        t.objects.resize(2);
        ++t.cfg.run_id;
        t.step();
        ASSERT_TRUE(!t.ego().safe_stop && t.ego().autopilot_engaged && t.ego().accel == 0.0f);
        ASSERT_TRUE(t.trajectory().maneuver == Maneuver::KEEP_LANE);
        ASSERT_TRUE(t.display().state == (yellow ? AdasState::STOPPING : AdasState::CRUISE));
        t.run(1.5f);
        if (yellow) {
            t.features.intersections[0].state = TrafficLightState::RED;
            t.run(8.0f);
            ASSERT_LE(t.front(), light.stop_line_s);   // far enough away this time
        } else {
            ASSERT_TRUE(!t.ego().safe_stop);
            slowest = std::min(slowest, t.ego().speed_kph);
            ASSERT_GE(slowest, 49.0f);                 // nothing left to brake for
        }
    }
    PASS(text({ { "km/h afterwards", slowest } }));
    Logger::setGlobalLevel(LogLevel::ERROR);
}

int main() {
    std::cout << "═══ Planner Closed-Loop Tests ═══" << std::endl;
    Logger::setGlobalLevel(LogLevel::ERROR);

    test_free_drive();
    test_standing_car();
    test_lead_emergency_stop();
    test_steady_following();
    test_cut_in();
    test_harmless_cut_in();
    test_leader_stops_between_lanes();
    test_stop_and_go();
    test_wide_neighbours();
    test_overtake();
    test_waits_for_the_left();
    test_signal_is_readable();
    test_no_change_at_junction();
    test_no_pointless_changes();
    test_blocked_lane_changes();
    test_abort();
    test_brake_during_change();
    test_leftmost_lane();
    test_merging_vehicle();
    test_red_light();
    test_yellow();
    test_light_cycles();
    test_blocked_junction();
    test_crosswalk();
    test_pedestrian_steps_out();
    test_crossing_vehicle();
    test_crossing_traffic_is_no_lead();
    test_bend_speed();
    test_lost_commands();
    test_unreliable_link();
    test_lost_commands_in_lane_change();
    test_lost_commands_in_emergency();
    test_no_object_data();
    test_run_reset();
    test_run_reset_from_alarm();

    std::cout << "\n" << tests_passed << "/" << tests_total << " tests passed." << std::endl;
    return (tests_passed == tests_total) ? 0 : 1;
}
