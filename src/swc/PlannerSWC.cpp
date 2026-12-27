#include "swc/PlannerSWC.hpp"
#include "swc/EgoVehicleSWC.hpp"
#include <algorithm>
#include <cmath>

namespace adas {

using namespace planning;

namespace {

// ─── Stops ─────────────────────────────────────────────────────────────────
constexpr float32 kLineMargin          = 1.5f;    ///< Front bumper to stop line [m]
constexpr float32 kCrosswalkHalfWidth  = 2.0f;    ///< [m]
constexpr float32 kCrosswalkMargin     = 3.3f;    ///< Front bumper to the zebra's near edge [m]
constexpr float32 kObstacleMargin      = 3.0f;    ///< Front bumper to a pedestrian or crossing vehicle [m]
constexpr float32 kJunctionEnd         = 20.0f;   ///< Crossing road ends this far behind the stop line [m]
constexpr float32 kYellowStopDecel     = 2.7f;    ///< Harder than this to stop → clear the junction [m/s²]
constexpr float32 kLastResortStopDecel = 4.5f;    ///< Accepted when neither stopping nor clearing is comfortable
constexpr float32 kMaxStopDecel        = 6.0f;    ///< [m/s²]

// ─── Emergency brake ───────────────────────────────────────────────────────
constexpr float32 kAebTriggerDecel = 4.2f;   ///< Beyond what the comfort law may do [m/s²]
constexpr float32 kAebReleaseDecel = 1.8f;   ///< [m/s²]
constexpr float32 kAebTriggerTtc   = 0.9f;   ///< [s]
constexpr float32 kAebMinDecel     = 4.5f;   ///< [m/s²]
constexpr float32 kAebReleaseDelay = 0.25f;  ///< [s]
constexpr float32 kAebHoldTime     = 1.0f;   ///< Brake held after stopping behind an obstacle [s]
constexpr float32 kAebStayPut      = 6.0f;   ///< Then no rolling up to it for a while [s]
constexpr float32 kAebMinOnTime    = 0.5f;   ///< [s]

// ─── Lane changes ──────────────────────────────────────────────────────────
constexpr float32 kSignalTime         = 0.8f;    ///< Indicator before moving [s]
constexpr float32 kMinSignalTime      = 0.6f;    ///< One blink: shorter than that nobody understands it [s]
constexpr float32 kChangeTime         = 4.5f;    ///< Duration of the lateral move [s]
constexpr float32 kChangeMinSpeed     = 7.0f;    ///< [m/s]
constexpr float32 kPointOfNoReturn    = 0.6f;    ///< Fraction of the lane width
constexpr float32 kMaxLateralComfort  = 1.5f;    ///< [m/s²]
constexpr float32 kReturnAccel        = 2.0f;    ///< When backing out of a lane change [m/s²]

// Lane cost [m/s of mean speed lost] = expected loss + preference for the right.
constexpr float32 kLaneBias[kNumLanes] = { 4.0f, 1.0f, 0.5f, 0.0f };
constexpr float32 kChangeCost          = 0.3f;   ///< Every change has to earn this
constexpr float32 kOvertakeMargin      = 0.7f;   ///< Extra benefit required for leaving to the left
constexpr float32 kPassRightCost       = 3.0f;   ///< Passing on the wrong side
constexpr float32 kRampCost            = 0.6f;   ///< Lane 3 next to an on-ramp ...
constexpr float32 kRampTrafficCost     = 1.6f;   ///< ... and with somebody about to merge
constexpr float32 kLane0MinLoss        = 4.0f;   ///< Lanes 1-3 must all be at least this slow
constexpr float32 kLane0MinGain        = 3.0f;

constexpr float32 kStrategyPeriod = 0.1f;        ///< [s]

constexpr TimeMask kAnticipation = (TimeMask{1} << 25) - 1;   ///< Reacting to cut-ins 2.5 s ahead

/// Constant deceleration from v to a stop within dist.
float32 stopDecel(float32 v, float32 dist) {
    return v * v / (2.0f * std::max(dist, 0.1f));
}

} // namespace

// ═══════════════════════════════════════════════════════════════════════════
//  Lifecycle
// ═══════════════════════════════════════════════════════════════════════════

PlannerSWC::PlannerSWC()
    : ComponentBase("PlannerSWC") {}

bool PlannerSWC::onInit() {
    world_ = {};
    return true;
}

bool PlannerSWC::onConfigure() {
    return port_scenario_config.isConnected() && port_ego_state.isConnected() &&
           port_object_list.isConnected() && port_road_geometry.isConnected() &&
           port_road_features.isConnected();
}

void PlannerSWC::onShutdown() {}

void PlannerSWC::onStep(float dt) {
    const uint32 run_id = port_scenario_config.read().run_id;
    if (run_id != run_id_) {
        run_id_ = run_id;
        world_  = {};
    }

    perceive(dt);

    LaneState& lane = world_.lane;
    if (ego_.safe_stop) {
        // The vehicle takes nothing but the brake from us. Keep a plan ready that picks up from wherever it is.
        const int here = nearestLane(ego_.d);
        lane         = {};
        lane.lane    = lane.target = here;
        lane.profile = LateralProfile::within({ ego_.d, ego_.v_lat, ego_.a_lat, 0.0f }, laneCenter(here),
                                              kMaxLateralComfort, 2.0f, 6.0f);
    } else {
        lane.clock += dt * clockRate(lane.profile.at(lane.clock));
    }
    plan_.path = pathAlong(lane.profile, lane.clock, 0.0f);
    planAlong(plan_);

    collectStops();
    updateStrategy(dt);

    // ─── Longitudinal ──────────────────────────────────────────────────
    const boolean blind = !port_object_list.read().is_valid;
    Demand demand = longitudinalDemand(plan_, 0, ego_.s, ego_.v);
    if (blind) demand = { std::min(demand.accel, -2.5f), DriveReason::NO_OBJECT_DATA, 0.0f, 0.0f };

    const float32 request = holdAtStandstill(demand);
    if (!world_.holding && ego_.v < 0.1f && request > 0.0f) {
        world_.accel = std::max(world_.accel, 0.0f);   // the brake is released at once, only the throttle is gentle
    }
    world_.accel = limitJerk(world_.accel, request, dt);

    const float32 emergency = emergencyBrake(dt);
    if (world_.aeb.active) {
        world_.accel  = std::min(world_.accel, -emergency);
        demand.reason = DriveReason::EMERGENCY;
    }

    // ─── Publish ───────────────────────────────────────────────────────
    const Trajectory trajectory = buildTrajectory(demand, simulate(plan_));
    port_best_trajectory.write(trajectory);
    port_decision_text.write(describe(demand, trajectory));

    ControlCommand cmd;
    cmd.accel         = std::clamp(world_.accel, -EgoVehicleSWC::kMaxDecel, EgoVehicleSWC::kMaxAccel);
    cmd.lateral_accel = steer(dt);
    cmd.target_speed  = trajectory.target_speed;
    cmd.maneuver      = trajectory.maneuver;
    port_control_command.write(e2e_.protect(cmd));
}

// ═══════════════════════════════════════════════════════════════════════════
//  Perception
// ═══════════════════════════════════════════════════════════════════════════

void PlannerSWC::perceive(float32 dt) {
    const EgoState& in = port_ego_state.read();
    ego_.s         = in.world_y;
    ego_.d         = in.lane_x;
    ego_.v         = in.speed_kph / 3.6f;
    ego_.v_lat     = in.lateral_speed;
    ego_.a_lat     = world_.has_history ? (in.lateral_speed - world_.previous_v_lat) / dt : 0.0f;
    ego_.safe_stop = in.safe_stop;
    world_.previous_v_lat = in.lateral_speed;
    world_.has_history    = true;

    const ObjectList& objects = port_object_list.read();
    track_count_ = 0;
    for (size_t i = 0; i < std::min(objects.count, kMaxObjects); ++i) {
        tracks_[track_count_++] = makeTrack(objects.objects[i]);
    }

    envelope_.build(port_road_geometry.read(), port_scenario_config.read().speed_limit / 3.6f);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Stop points
// ═══════════════════════════════════════════════════════════════════════════

void PlannerSWC::collectStops() {
    stop_count_ = 0;
    const RoadFeatures& features = port_road_features.read();
    addLightStops(features);
    addCrosswalkStops(features);
    addCrossingStops();
}

void PlannerSWC::addStop(float32 s, DriveReason reason) {
    if (stop_count_ >= stops_.size()) return;
    const float32 needed = stopDecel(ego_.v, s - (ego_.s + kHalfEgoLength));
    stops_[stop_count_++] = { s, std::clamp(1.25f * needed, kMaxFollowDecel, kMaxStopDecel), reason };
}

/// Yellow: brake if that is comfortable, otherwise clear the junction. The decision
/// stands until the light is green again, or something else has slowed us down.
boolean PlannerSWC::decideToClear(const Intersection& light, float32 dist, float32 needed) {
    auto& all = world_.lights;
    auto  it  = std::find_if(all.begin(), all.end(), [&light](const LightDecision& l) {
        return l.made && std::abs(l.stop_line_s - light.stop_line_s) < 1.0f;
    });
    if (light.state == TrafficLightState::GREEN) {
        if (it != all.end()) *it = {};
        return false;
    }
    if (it == all.end()) {
        // Red from the first moment we see it: there is nothing to decide
        if (light.state == TrafficLightState::RED) return false;
        // Take a free entry, or the one we have left behind the furthest
        it = std::min_element(all.begin(), all.end(), [](const LightDecision& a, const LightDecision& b) {
            return a.made == b.made ? a.stop_line_s < b.stop_line_s : !a.made;
        });
        const boolean arrives_in_time = dist < ego_.v * light.time_to_change;
        *it = { light.stop_line_s, true,
                needed > (arrives_in_time ? kYellowStopDecel : kLastResortStopDecel) };
    } else if (it->go && needed < 0.6f * kYellowStopDecel) {
        it->go = false;
    }
    return it->go;
}

void PlannerSWC::addLightStops(const RoadFeatures& features) {
    const float32 front = ego_.s + kHalfEgoLength;

    for (size_t i = 0; i < features.intersection_count; ++i) {
        const Intersection& x = features.intersections[i];
        const float32 dist = x.stop_line_s - front;
        // Over the line and rolling: we are crossing it, stopping now would block the junction
        if (dist < -3.0f || (dist < 0.0f && ego_.v > 1.0f)) continue;

        const float32 needed   = stopDecel(ego_.v, dist - 0.5f - 0.2f * ego_.v);
        const boolean clear_it = decideToClear(x, dist, needed);

        if (x.state != TrafficLightState::GREEN) {
            // A light that turns red a moment before we reach it finds us committed
            if (clear_it && (x.state == TrafficLightState::YELLOW || needed > kLastResortStopDecel)) continue;
            addStop(x.stop_line_s - kLineMargin, x.state == TrafficLightState::RED ? DriveReason::RED_LIGHT
                                                                                   : DriveReason::YELLOW_LIGHT);
        } else if (dist > 0.0f && needed < kYellowStopDecel) {
            // Do not enter a junction we cannot leave again
            const float32 needed_room = x.stop_line_s + kJunctionEnd + kEgoLength + kStandstillGap;
            for (size_t k = 0; k < track_count_; ++k) {
                const Track& t = tracks_[k];
                if (t.crossing || !(plan_.masks[k] & 1u) || t.v > 2.0f || t.a > 0.3f) continue;
                if (t.rear() < x.stop_line_s || t.rear() > needed_room) continue;
                addStop(x.stop_line_s - kLineMargin, DriveReason::JUNCTION_BLOCKED);
                break;
            }
        }
    }
}

void PlannerSWC::addCrosswalkStops(const RoadFeatures& features) {
    const float32 front = ego_.s + kHalfEgoLength;

    for (size_t i = 0; i < features.crosswalk_count; ++i) {
        const Crosswalk& c = features.crosswalks[i];
        const float32 edge = c.s - kCrosswalkHalfWidth;
        if (!c.occupied || front > edge - 0.3f) continue;

        if (stopDecel(ego_.v, edge - kCrosswalkMargin - front) <= kYellowStopDecel) {
            addStop(edge - kCrosswalkMargin, DriveReason::CROSSWALK);
        } else if (stopDecel(ego_.v, edge - 1.0f - front) <= kLastResortStopDecel) {
            addStop(edge - 1.0f, DriveReason::CROSSWALK);
        }
        // Too late to stop for the crossing as such. Whether anybody on it is
        // actually in our way is decided per pedestrian below.
    }
}

void PlannerSWC::addCrossingStops() {
    for (size_t k = 0; k < track_count_; ++k) {
        const Track& t = tracks_[k];
        if (!t.crossing || plan_.masks[k] == 0) continue;
        if (t.rear() < ego_.s + kHalfEgoLength) continue;

        TimeWindow pass = passingTime(t, ego_.s, ego_.v, 1.5f);
        if (ego_.v < 3.0f) {
            // Setting off: it takes a moment to get past, and nobody starts driving towards a pedestrian
            const float32 way = t.front() - (ego_.s - kHalfEgoLength);
            pass = { 0.0f, std::sqrt(ego_.v * ego_.v + 2.0f * way) - ego_.v };
        }
        if ((plan_.masks[k] & windowMask(pass.from - 0.8f, pass.to + 0.8f)) == 0) continue;

        addStop(t.rear() - kObstacleMargin, t.class_id == ObjectClass::PEDESTRIAN
                                                ? DriveReason::PEDESTRIAN : DriveReason::CROSSING_TRAFFIC);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  Longitudinal control
// ═══════════════════════════════════════════════════════════════════════════

/// The most restrictive constraint at grid step `step` with the ego at (s, v).
PlannerSWC::Demand PlannerSWC::longitudinalDemand(const PathPlan& plan, int step, float32 s, float32 v) const {
    constexpr float32 kNoticeable = 0.05f;   // [m/s²] before a constraint is named as the reason

    const float32 time  = static_cast<float32>(step) * kGridStep;
    const float32 free  = envelope_.freeAccel(s, v);
    const float32 limit = port_scenario_config.read().speed_limit / 3.6f;
    Demand best;
    best.accel = free;
    if (envelope_.speedAt(s) < limit - 1.0f && free < 0.3f) best.reason = DriveReason::BEND;

    const auto constrain = [&best, free](float32 accel, DriveReason reason, float32 gap, float32 speed) {
        if (accel >= best.accel) return;
        best.accel = accel;
        if (accel < free - kNoticeable) { best.reason = reason; best.gap = gap; best.lead_speed = speed; }
    };

    for (size_t i = 0; i < stop_count_; ++i) {
        const float32 dist = stops_[i].s - (s + kHalfEgoLength);
        constrain(stopAccel(v, dist, stops_[i].max_decel), stops_[i].reason, dist, 0.0f);
    }

    for (size_t k = 0; k < track_count_; ++k) {
        const Track& t = tracks_[k];
        if (t.crossing) continue;

        const Track::Motion m   = t.at(time);
        const float32       gap = m.s - t.half_s - (s + kHalfEgoLength);
        if (m.s < s) continue;   // level with us or behind

        const TimeMask mask = maskFrom(plan.masks[k], step);
        if ((mask & kAnticipation) == 0) {
            // Somebody on the acceleration lane who needs our lane: lift off the throttle early
            const boolean wants_in = t.lane == kRampLane && t.target_lane == kNumLanes - 1 && gap < 60.0f &&
                std::abs(plan.path[static_cast<size_t>(step)] - laneCenter(kNumLanes - 1)) < 1.0f;
            if (wants_in) {
                const float32 courtesy = -1.2f - 0.8f * std::clamp(1.0f - gap / 8.0f, 0.0f, 1.0f);
                constrain(std::max(followAccel(v, free, gap, m.v, m.a), courtesy), DriveReason::MERGING_TRAFFIC, gap, m.v);
            }
            continue;
        }

        float32 accel = followAccel(v, free, gap, m.v, m.a);
        if (mask & 1u) {
            const int clear = firstBit(~mask);
            if (clear < 40 && maskFrom(mask, clear) == 0) {
                // The paths separate, for good, at a known time (we pull out, or it turns off).
                // Until then the gap may shrink, but not below a safe remainder.
                const float32 t_clear   = std::max(static_cast<float32>(clear) * kGridStep, 0.5f);
                const float32 remainder = std::max(4.0f, 0.35f * v);
                float32 allowed = 2.0f * (gap - remainder + (m.v - v) * t_clear) / (t_clear * t_clear);
                // If it is the other one who leaves, he may still change his mind
                const boolean we_leave = std::abs(plan.path[static_cast<size_t>(std::min(step + clear, kGridSize - 1))] -
                                                  plan.path[static_cast<size_t>(step)]) > 0.5f;
                if (!we_leave) allowed = std::min(allowed, 0.3f);
                accel = std::max(accel, std::min(allowed, free));
            }
        } else {
            // Not in our way yet. If we are past it by the time it is, it is not our leader.
            const float32 t_enter = static_cast<float32>(firstBit(mask)) * kGridStep;
            const float32 gap_then = gap + (m.v - v) * t_enter;
            if (gap_then + 2.0f * t.half_s + kEgoLength < -3.0f) continue;
        }
        constrain(accel, std::abs(t.v_lat) > 0.2f && !(mask & 1u) ? DriveReason::CUT_IN : DriveReason::FOLLOW, gap, m.v);
    }
    return best;
}

/// Turns "almost standing, nowhere to go" into a firm hold, and back into a
/// start only once there is room worth driving into.
float32 PlannerSWC::holdAtStandstill(const Demand& demand) {
    if (ego_.v > 0.3f) {
        world_.holding = false;
        return demand.accel;
    }
    const boolean stay_put = world_.aeb.stay_put > 0.0f && demand.reason == DriveReason::FOLLOW &&
                             demand.lead_speed < 0.3f;
    if (stay_put || (world_.holding ? demand.accel < 0.6f : demand.accel < 0.4f)) {
        world_.holding = true;
        return -1.0f;
    }
    world_.holding = false;
    return demand.accel;
}

/// Runs the comfort law forward along a path.
PlannerSWC::Rollout PlannerSWC::simulate(const PathPlan& plan) const {
    Rollout r;
    float32 s = ego_.s;
    float32 v = ego_.v;
    float32 a = world_.accel;
    r.s[0]      = s;
    r.v[0]      = v;
    r.min_accel = a;
    r.min_speed = v;
    for (int i = 1; i < kGridSize; ++i) {
        const float32 request = longitudinalDemand(plan, i - 1, s, v).accel;
        a = limitJerk(a, v < 0.3f && request < 0.6f ? std::min(request, 0.0f) : request, kGridStep);
        const float32 v_next = std::max(0.0f, v + a * kGridStep);
        s += 0.5f * (v + v_next) * kGridStep;
        v = v_next;
        const auto k = static_cast<size_t>(i);
        r.s[k] = s;
        r.v[k] = v;
        r.min_accel = std::min(r.min_accel, a);
        r.min_speed = std::min(r.min_speed, v);
    }
    return r;
}

/// Independent collision check. Returns the deceleration to apply while active.
float32 PlannerSWC::emergencyBrake(float32 dt) {
    AebState& aeb = world_.aeb;
    aeb.stay_put = std::max(0.0f, aeb.stay_put - dt);

    Threat  worst;
    boolean standing_obstacle = false;
    for (size_t k = 0; k < track_count_; ++k) {
        const Track& t = tracks_[k];
        const Threat threat = assessThreat(t, plan_.tight[k], ego_.s, ego_.v);
        if (threat.decel > worst.decel) worst = threat;
        // What made us brake now stands in front of us: finish the stop
        standing_obstacle = standing_obstacle || (aeb.active && t.id == aeb.object_id && !t.crossing && t.v < 1.0f &&
                                                  (plan_.tight[k] & 1u) && t.rear() - ego_.s < 30.0f);
    }

    const boolean critical = worst.decel > kAebTriggerDecel ||
                             (worst.ttc < kAebTriggerTtc && worst.decel > 0.6f * kAebTriggerDecel);
    if (critical && !aeb.active) {
        aeb.active     = true;
        aeb.clear_time = aeb.on_time = 0.0f;
        log_.warn("Emergency brake: object " + std::to_string(worst.object_id));
    }
    if (!aeb.active) return 0.0f;
    if (worst.object_id != 0) aeb.object_id = worst.object_id;

    const boolean resolved = standing_obstacle ? ego_.v < 0.05f : worst.decel < kAebReleaseDecel;
    aeb.on_time   += dt;
    aeb.clear_time = resolved ? aeb.clear_time + dt : 0.0f;
    if (aeb.on_time > kAebMinOnTime && aeb.clear_time > (standing_obstacle ? kAebHoldTime : kAebReleaseDelay)) {
        aeb = {};
        if (standing_obstacle) aeb.stay_put = kAebStayPut;
        return 0.0f;
    }
    // Brake harder than strictly necessary: the prediction may be too optimistic
    return std::clamp(1.2f * worst.decel + 1.0f, kAebMinDecel, EgoVehicleSWC::kMaxDecel);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Lane strategy
// ═══════════════════════════════════════════════════════════════════════════

void PlannerSWC::updateStrategy(float32 dt) {
    LaneState& lane = world_.lane;
    lane.cooldown_left  = std::max(0.0f, lane.cooldown_left - dt);
    lane.cooldown_right = std::max(0.0f, lane.cooldown_right - dt);
    if (ego_.safe_stop) return;

    world_.strategy_timer -= dt;
    if (world_.strategy_timer <= 0.0f) {
        world_.strategy_timer = kStrategyPeriod;
        evaluateLanes();
    }

    switch (lane.phase) {
        case LateralPhase::KEEP:
            considerLaneChange(dt);
            break;
        case LateralPhase::SIGNAL:
            lane.signalling += dt;
            superviseLaneChange();
            break;
        case LateralPhase::MOVE:
            superviseLaneChange();
            break;
        case LateralPhase::RETURN:
            if (lane.clock >= lane.profile.duration()) lane.phase = LateralPhase::KEEP;
            break;
    }
}

/// Expected speed loss against an open road when driving in `lane` from now on.
float32 PlannerSWC::laneLoss(int lane, float32& far_loss) const {
    constexpr float32 kStep      = 0.4f;   // [s]
    constexpr int     kNearSteps = 25;     // 10 s
    constexpr int     kFarSteps  = 70;     // 28 s
    constexpr float32 kBrakeTime = 1.5f;   // a lead does not brake to a standstill just because it brakes now

    std::array<const Track*, kMaxObjects> leads{};
    std::array<float32, kMaxObjects>      leaves_at{};
    size_t lead_count = 0;
    for (size_t k = 0; k < track_count_; ++k) {
        if (!usesLane(tracks_[k], lane) || tracks_[k].s <= ego_.s) continue;
        leads[lead_count]       = &tracks_[k];
        leaves_at[lead_count++] = leavesLaneAt(tracks_[k], lane);
    }
    far_loss = 0.0f;
    if (lead_count == 0) return 0.0f;

    float32 s = ego_.s, v = ego_.v, s_free = ego_.s, v_free = ego_.v;
    float32 lost = 0.0f, near_loss = 0.0f;
    for (int i = 0; i < kFarSteps; ++i) {
        const float32 time = static_cast<float32>(i) * kStep;
        const float32 free = envelope_.freeAccel(s, v);
        float32 a = free;
        for (size_t k = 0; k < lead_count; ++k) {
            if (time > leaves_at[k]) continue;
            const Track::Motion m = leads[k]->at(time, kBrakeTime);
            a = std::min(a, followAccel(v, free, m.s - leads[k]->half_s - (s + kHalfEgoLength), m.v, m.a));
        }
        const float32 a_free = envelope_.freeAccel(s_free, v_free);
        s      += v * kStep;
        s_free += v_free * kStep;
        v       = std::max(0.0f, v + a * kStep);
        v_free  = std::max(0.0f, v_free + a_free * kStep);
        lost   += std::max(0.0f, v_free - v);
        if (i + 1 == kNearSteps) near_loss = lost / static_cast<float32>(kNearSteps);
    }
    far_loss = lost / static_cast<float32>(kFarSteps);
    return near_loss;
}

void PlannerSWC::evaluateLanes() {
    LaneCosts& c = world_.costs;
    boolean ramp_traffic = false;
    const boolean ramp = nearRamp(8.0f, ramp_traffic);
    for (int l = 0; l < kNumLanes; ++l) {
        const auto i = static_cast<size_t>(l);
        c.near_loss[i] = laneLoss(l, c.far_loss[i]);
        c.cost[i]      = c.near_loss[i] + kLaneBias[l];
    }
    if (ramp) c.cost[kNumLanes - 1] += kRampCost + (ramp_traffic ? kRampTrafficCost : 0.0f);
}

/// Is an on-ramp beside us now or within the given time? Reports merging traffic on it.
boolean PlannerSWC::nearRamp(float32 seconds, boolean& traffic) const {
    const RoadFeatures& features = port_road_features.read();
    boolean near = false;
    for (size_t i = 0; i < features.ramp_count; ++i) {
        near = near || (features.ramps[i].end_s + 10.0f > ego_.s &&
                        features.ramps[i].start_s - 30.0f < ego_.s + seconds * ego_.v);
    }
    traffic = false;
    for (size_t k = 0; near && k < track_count_; ++k) {
        const Track& t = tracks_[k];
        const float32 ahead = t.s - ego_.s;
        traffic = traffic || (t.lane == kRampLane && ahead > -40.0f && ahead < 80.0f);
    }
    return near;
}

/// Junctions and crossings are no place for a lane change. True if one lies
/// within the distance covered in the given time.
boolean PlannerSWC::nearConflictZone(float32 seconds) const {
    const RoadFeatures& features = port_road_features.read();
    const float32 front = ego_.s + kHalfEgoLength + ego_.v * seconds;
    const float32 rear  = ego_.s - kHalfEgoLength;
    for (size_t i = 0; i < features.intersection_count; ++i) {
        const float32 line = features.intersections[i].stop_line_s;
        if (front > line - 15.0f && rear < line + kJunctionEnd) return true;
    }
    for (size_t i = 0; i < features.crosswalk_count; ++i) {
        const float32 s = features.crosswalks[i].s;
        if (front > s - 12.0f && rear < s + kCrosswalkHalfWidth) return true;
    }
    return false;
}

void PlannerSWC::considerLaneChange(float32 dt) {
    LaneState&       lane  = world_.lane;
    const LaneCosts& costs = world_.costs;
    const auto       here  = static_cast<size_t>(lane.lane);

    const boolean allowed = ego_.v > kChangeMinSpeed && world_.accel > -2.2f && !world_.aeb.active &&
                            port_object_list.read().is_valid &&
                            std::abs(ego_.d - laneCenter(lane.lane)) < 0.3f &&
                            !nearConflictZone(kSignalTime + kChangeTime + 1.0f);
    if (!allowed) { lane.wish = 0; lane.wish_time = 0.0f; return; }

    const boolean held_up = costs.near_loss[here] > 1.0f;

    // ─── Benefit of going left: get past something slower, or clear the merge lane ───
    float32 gain_left = -1.0f;
    if (lane.lane > 0 && lane.cooldown_left <= 0.0f) {
        const auto to = here - 1;
        const float32 best_regular = std::min({ costs.near_loss[1], costs.near_loss[2], costs.near_loss[3] });
        const boolean only_lane0_flows = best_regular > kLane0MinLoss &&
                                         costs.near_loss[0] < best_regular - kLane0MinGain;
        if (only_lane0_flows) {
            // Worth working our way over there, even through lanes that are no better than ours
            gain_left = costs.cost[here] - costs.cost[0] - kChangeCost - kOvertakeMargin;
        } else if (to > 0) {
            gain_left = costs.cost[here] - costs.cost[to] - kChangeCost - kOvertakeMargin;
        }
    }
    // ─── Benefit of going right: the rule to keep right, judged with a longer view so
    //     that we do not tuck in just to pull out again ──────────────────────────────
    float32 gain_right = -1.0f;
    boolean ramp_traffic = false;
    if (lane.lane < kNumLanes - 1 && lane.cooldown_right <= 0.0f &&
        !(lane.lane == kNumLanes - 2 && nearRamp(kSignalTime + kChangeTime + 2.0f, ramp_traffic))) {
        const auto to = here + 1;
        gain_right = costs.far_loss[here] - costs.far_loss[to] + kLaneBias[here] - kLaneBias[to] - kChangeCost -
                     (held_up ? kPassRightCost : 0.0f);
    }

    const int wish = gain_left <= 0.0f && gain_right <= 0.0f ? 0
                   : held_up ? (gain_left > 0.0f ? -1 : 1)
                             : (gain_left > gain_right ? -1 : 1);
    if (wish == 0 || wish != lane.wish) {
        lane.wish      = wish;
        lane.wish_time = 0.0f;
        return;
    }
    lane.wish_time += dt;
    if (lane.wish_time < 0.4f) return;

    const auto tryTo = [this, &lane, held_up](int direction) {
        const int target = lane.lane + direction;
        PathPlan  plan;
        plan.path = pathAlong(LateralProfile({ ego_.d, 0.0f, 0.0f, 0.0f }, laneCenter(target), kChangeTime),
                              0.0f, kSignalTime);
        planAlong(plan);
        if (!changeIsSafe(target, plan, kSignalTime + kChangeTime)) return false;

        lane.phase      = LateralPhase::SIGNAL;
        lane.target     = target;
        lane.signalling = 0.0f;
        lane.wish       = 0;
        lane.reason     = held_up        ? DriveReason::OVERTAKE
                        : direction > 0  ? DriveReason::KEEP_RIGHT
                                         : DriveReason::MAKE_ROOM;
        plan_ = plan;
        return true;
    };

    if (tryTo(wish)) return;
    // No gap on the right for a while: the left will do if it helps as well. Never the
    // other way round, a slower vehicle is not passed on the right just because the left is busy.
    if (wish > 0 && lane.wish_time > 3.0f && gain_left > 0.0f) tryTo(-1);
}

/// Cancels, starts, aborts or finishes the lane change in progress.
void PlannerSWC::superviseLaneChange() {
    LaneState& lane = world_.lane;

    if (lane.phase == LateralPhase::SIGNAL) {
        const float32 wait = std::max(0.0f, kSignalTime - lane.signalling);
        const LateralProfile change({ ego_.d, ego_.v_lat, ego_.a_lat, 0.0f }, laneCenter(lane.target), kChangeTime);
        PathPlan plan;
        plan.path = pathAlong(change, 0.0f, wait);
        planAlong(plan);

        // Whoever held us up may have made way in the meantime
        const boolean pointless = lane.reason == DriveReason::OVERTAKE &&
                                  world_.costs.near_loss[static_cast<size_t>(lane.lane)] < 0.6f;
        const boolean ok = !pointless && !nearConflictZone(wait + kChangeTime) &&
                           changeIsSafe(lane.target, plan, wait + kChangeTime);
        const boolean give_up = world_.aeb.active || !port_object_list.read().is_valid;
        if (give_up || (!ok && lane.signalling >= kMinSignalTime)) {
            lane.phase          = LateralPhase::KEEP;
            lane.target         = lane.lane;
            lane.cooldown_left  = std::max(lane.cooldown_left, 1.5f);
            lane.cooldown_right = std::max(lane.cooldown_right, 1.5f);
            return;
        }
        if (!ok) return;   // stay in the lane for now, the next moment it may fit again
        plan_ = plan;
        if (wait <= 0.0f) {
            lane.phase   = LateralPhase::MOVE;
            lane.profile = change;
            lane.clock   = 0.0f;
        }
        return;
    }

    const float32 progress = std::abs(ego_.d - laneCenter(lane.lane)) / kLaneWidth;
    const float32 remaining = std::max(0.0f, lane.profile.duration() - lane.clock);

    if (remaining <= 0.0f && progress > 0.9f) {
        const boolean to_left = lane.target < lane.lane;
        lane.lane  = lane.target;
        lane.phase = LateralPhase::KEEP;
        lane.cooldown_left  = to_left ? 1.5f : 4.0f;
        lane.cooldown_right = to_left ? 4.0f : 2.5f;
        return;
    }
    if (progress < kPointOfNoReturn && !changeIsSafe(lane.target, plan_, remaining)) returnToLane();
}

/// Backs out of a lane change, provided nobody has filled our old place.
void PlannerSWC::returnToLane() {
    LaneState& lane = world_.lane;
    for (size_t k = 0; k < track_count_; ++k) {
        const Track& t = tracks_[k];
        if (!usesLane(t, lane.lane)) continue;
        const float32 soon = 1.5f;
        const float32 now_gap  = std::abs(t.s - ego_.s) - t.half_s - kHalfEgoLength;
        const float32 then_gap = std::abs(t.at(soon).s - (ego_.s + ego_.v * soon)) - t.half_s - kHalfEgoLength;
        if (std::min(now_gap, then_gap) < 1.0f) return;
    }
    lane.phase   = LateralPhase::RETURN;
    lane.target  = lane.lane;
    lane.clock   = 0.0f;
    lane.profile = LateralProfile::within({ ego_.d, ego_.v_lat, ego_.a_lat, 0.0f }, laneCenter(lane.lane),
                                          kReturnAccel, 1.5f, 5.0f);
    lane.cooldown_left  = 4.0f;
    lane.cooldown_right = 4.0f;
    plan_.path = pathAlong(lane.profile, 0.0f, 0.0f);
    planAlong(plan_);
}

/**
 * Follows everybody who uses, or is about to use, the target lane through the whole
 * manoeuvre. The margins shrink a little once we signal, so that the indicator does
 * not go on and off again at the limit, and a lot once we move: backing out is not
 * free either, so a change under way is only given up for a real conflict.
 */
boolean PlannerSWC::changeIsSafe(int target, const PathPlan& plan, float32 until) const {
    const boolean started = world_.lane.phase == LateralPhase::MOVE;
    const float32 relief  = world_.lane.phase == LateralPhase::SIGNAL ? 1.0f : 0.0f;
    const Rollout ego = simulate(plan);
    if (!started && (ego.min_accel < -2.2f || ego.min_speed < kChangeMinSpeed - 1.5f)) return false;

    const int   steps      = std::min(static_cast<int>(until / kGridStep) + 1, kGridSize);
    const float32 rear_decel = started ? 3.0f : 1.5f;    // what we may ask of the driver behind
    const float32 rear_react = started ? 0.6f : 1.8f;    // seconds until he does it

    // The gap counts from the moment we start to move over
    int first = 0;
    while (first < steps - 1 && std::abs(plan.path[static_cast<size_t>(first)] - plan.path[0]) < 0.05f) ++first;

    for (size_t k = 0; k < track_count_; ++k) {
        const Track& t = tracks_[k];
        if (t.crossing) continue;

        const boolean claims_target = usesLane(t, target) || (t.indicator != 0 && t.lane + t.indicator == target);
        if (!claims_target) {
            // Whoever we leave behind or drive around must stay clear of us as well
            for (int i = 0; i < steps; ++i) {
                if (!(plan.tight[k] >> i & 1u)) continue;
                const float32 lead = t.at(static_cast<float32>(i) * kGridStep).s;
                if (lead < ego_.s) break;
                if (lead - t.half_s - (ego.s[static_cast<size_t>(i)] + kHalfEgoLength) < 1.5f) return false;
            }
            continue;
        }

        if (t.s >= ego_.s) {
            for (int i = first; i < steps; ++i) {
                const auto          n   = static_cast<size_t>(i);
                const Track::Motion m   = t.at(static_cast<float32>(i) * kGridStep);
                const float32       gap = m.s - t.half_s - (ego.s[n] + kHalfEgoLength);
                const float32 pulling_away = std::max(0.0f, m.v - ego.v[n]);
                const float32 margin = started ? 1.5f
                                               : std::max(3.0f, 2.0f + 0.5f * ego.v[n] - pulling_away) - relief;
                if (gap < margin) return false;
                if (requiredDecel(gap - 2.0f, ego.v[n], m.v, m.a, 0.0f) > (started ? 3.5f : 2.0f)) return false;
            }
        } else {
            float32 s = t.s;
            float32 v = t.v;
            for (int i = 0; i < steps; ++i) {
                const auto n = static_cast<size_t>(i);
                const float32 margin = started ? 1.0f + 0.1f * v : 3.0f + 0.5f * v - relief;
                if (i >= first && ego.s[n] - kHalfEgoLength - (s + t.half_s) < margin) return false;
                if (static_cast<float32>(i) * kGridStep > rear_react && v > ego.v[n]) v -= rear_decel * kGridStep;
                s += v * kGridStep;
            }
        }
    }
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Lateral control
// ═══════════════════════════════════════════════════════════════════════════

/// A car can only move sideways while it rolls. The lateral profile runs slower
/// when the vehicle does, and stands still when it stands.
float32 PlannerSWC::clockRate(const LateralState& ref) const {
    const float32 possible = 0.2f * ego_.v;
    return std::abs(ref.v) > possible ? possible / std::abs(ref.v) : 1.0f;
}

EgoPath PlannerSWC::pathAlong(const LateralProfile& profile, float32 clock, float32 delay) const {
    const LateralState now   = profile.at(clock);
    const float32      rate  = clockRate(now);
    const float32      error = ego_.d - now.d;
    EgoPath path;
    for (int i = 0; i < kGridSize; ++i) {
        const float32 t = static_cast<float32>(i) * kGridStep;
        path[static_cast<size_t>(i)] = profile.at(clock + std::max(0.0f, t - delay) * rate).d +
                                       error * std::exp(-1.2f * t);
    }
    return path;
}

void PlannerSWC::planAlong(PathPlan& plan) const {
    for (size_t k = 0; k < track_count_; ++k) {
        plan.masks[k] = corridorMask(tracks_[k], plan.path, clearanceFor(tracks_[k], false));
        plan.tight[k] = corridorMask(tracks_[k], plan.path, clearanceFor(tracks_[k], true));
    }
}

/// Feed-forward through the inverse actuator lag plus a damped position loop.
float32 PlannerSWC::steer(float32 dt) {
    constexpr float32 kPosition = 2.0f;   // [1/s²]
    constexpr float32 kDamping  = 2.8f;   // [1/s]

    LaneState& lane = world_.lane;
    if (std::abs(lane.profile.at(lane.clock).d - ego_.d) > 0.6f) {
        // Something else moved the vehicle (lost commands): plan again from here
        lane.profile = LateralProfile::within({ ego_.d, ego_.v_lat, ego_.a_lat, 0.0f }, lane.profile.target(),
                                              kMaxLateralComfort, 2.0f, 6.0f);
        lane.clock   = 0.0f;
    }

    const LateralState now   = lane.profile.at(lane.clock);
    const float32      rate  = clockRate(now);
    const LateralState ahead = lane.profile.at(lane.clock + 0.5f * rate * dt);
    const float32 feed_forward = rate * rate * (ahead.a + EgoVehicleSWC::kLateralLag * rate * ahead.j);
    const float32 feedback     = kPosition * (now.d - ego_.d) + kDamping * (rate * now.v - ego_.v_lat);
    return std::clamp(feed_forward + feedback, -3.0f, 3.0f);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Output
// ═══════════════════════════════════════════════════════════════════════════

Maneuver PlannerSWC::maneuver() const {
    if (world_.aeb.active) return Maneuver::EMERGENCY_BRAKE;
    const LaneState& lane = world_.lane;
    if (lane.phase == LateralPhase::SIGNAL || lane.phase == LateralPhase::MOVE) {
        return lane.target < lane.lane ? Maneuver::LANE_CHANGE_LEFT : Maneuver::LANE_CHANGE_RIGHT;
    }
    return Maneuver::KEEP_LANE;
}

Trajectory PlannerSWC::buildTrajectory(const Demand& demand, const Rollout& rollout) const {
    constexpr size_t kPoints = 41;   // 4 s
    static_assert(kPoints <= kMaxTrajectoryPoints && kPoints <= static_cast<size_t>(kGridSize));

    const LaneState& lane = world_.lane;
    Trajectory out;
    out.maneuver    = maneuver();
    out.target_lane = lane.target;
    out.cost        = world_.costs.cost[static_cast<size_t>(lane.target)];
    out.valid       = true;
    out.point_count = kPoints;

    // Emergency and safe stop do not follow the comfort law: plain constant braking
    const boolean braking = world_.aeb.active || ego_.safe_stop;
    const float32 decel   = ego_.safe_stop ? std::max(EgoVehicleSWC::kSafeStopDecel, -port_ego_state.read().accel)
                                           : -world_.accel;
    float32 y = 0.0f;
    float32 v = ego_.v;
    for (size_t i = 0; i < kPoints; ++i) {
        if (braking) {
            out.points[i] = { ego_.safe_stop ? ego_.d : plan_.path[i], y, v };
            const float32 v_next = std::max(0.0f, v - decel * kGridStep);
            y += 0.5f * (v + v_next) * kGridStep;
            v  = v_next;
        } else {
            out.points[i] = { plan_.path[i], rollout.s[i] - ego_.s, rollout.v[i] };
        }
    }
    out.target_speed = out.points[kPoints - 1].v;

    const DriveReason reason = ego_.safe_stop                       ? DriveReason::SAFE_STOP
                             : world_.aeb.active                    ? DriveReason::EMERGENCY
                             : out.maneuver != Maneuver::KEEP_LANE  ? lane.reason
                             : lane.phase == LateralPhase::RETURN   ? DriveReason::CHANGE_ABORTED
                                                                    : demand.reason;
    out.description = reasonText(reason);
    return out;
}

std::string PlannerSWC::describe(const Demand& demand, const Trajectory& trajectory) const {
    std::string text;
    switch (trajectory.maneuver) {
        case Maneuver::KEEP_LANE:         text = "Keep lane ";            break;
        case Maneuver::LANE_CHANGE_LEFT:  text = "Change left to lane ";  break;
        case Maneuver::LANE_CHANGE_RIGHT: text = "Change right to lane "; break;
        case Maneuver::EMERGENCY_BRAKE:   text = "Emergency brake in lane "; break;
    }
    text += std::to_string(trajectory.target_lane) + ": " + trajectory.description;
    if (demand.gap > 0.0f && trajectory.maneuver == Maneuver::KEEP_LANE) {
        text += ", " + std::to_string(static_cast<int>(std::lround(demand.gap))) + " m";
    }
    return text;
}

} // namespace adas
