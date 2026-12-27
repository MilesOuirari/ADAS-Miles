#include "swc/EnvironmentModelSWC.hpp"
#include "world/RoadMath.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace adas {

using traffic::Body;
using traffic::Driver;
using traffic::Junction;
using traffic::Ramp;
using traffic::Zebra;
using traffic::followAccel;
using traffic::freeRoadAccel;
using traffic::laneBit;
using traffic::requiredDecel;
using traffic::safeAccel;

namespace {

// ─── Extent of the simulated world, relative to the ego [m] ────────────────
constexpr float32 kWorldRear     = -80.0f;
constexpr float32 kWorldFront    = 260.0f;
constexpr float32 kSpawnRearMin  = -79.0f,  kSpawnRearMax  = -74.0f;
constexpr float32 kSpawnFrontMin = 226.0f,  kSpawnFrontMax = 252.0f;

// ─── Driving ───────────────────────────────────────────────────────────────
constexpr float32 kComfortStop    = 2.8f;    ///< Hardest braking for a yellow light [m/s²]
constexpr float32 kCourtesyStop   = 2.4f;    ///< Hardest braking for people waiting at a crossing [m/s²]
constexpr float32 kBendAccel      = 2.2f;    ///< Lateral acceleration drivers accept in bends [m/s²]
constexpr float32 kMaxJerkUp      = 6.0f;    ///< [m/s³]
constexpr float32 kMaxJerkDown    = 30.0f;   ///< Full braking builds up in 0.3 s [m/s³]
constexpr float32 kMinChangeSpeed = 2.5f;    ///< No lane changes while crawling [m/s]
constexpr float32 kSignalAhead    = 1.0f;    ///< Indicator on before moving across [s]
constexpr float32 kRampRunway     = 32.0f;   ///< Road a waiting ramp vehicle keeps for merging from standstill [m]
constexpr float32 kEaseOff        = 2.0f;    ///< Hardest braking to let somebody in who only signals [m/s²]
constexpr float32 kLastResort     = 8.5f;    ///< Braking that is still attempted for red lights and people [m/s²]

// ─── Stop-and-go waves ─────────────────────────────────────────────────────
constexpr float32 kJamTopSpeed   = 25.0f / 3.6f;   ///< [m/s]
constexpr float32 kJamWaveLength = 130.0f;         ///< [m]
constexpr float32 kJamWaveSpeed  = 4.5f;           ///< Against the driving direction [m/s]
constexpr float32 kTwoPi         = 6.28318531f;
constexpr size_t  kJamVehicles   = 62;

boolean isHeavy(ObjectClass c) { return c == ObjectClass::TRUCK || c == ObjectClass::BUS; }

} // namespace

// ═══════════════════════════════════════════════════════════════════════════
//  Lifecycle
// ═══════════════════════════════════════════════════════════════════════════

EnvironmentModelSWC::EnvironmentModelSWC()
    : ComponentBase("EnvironmentModelSWC") {}

bool EnvironmentModelSWC::onInit() {
    vehicles_.reserve(kMaxObjects);
    bodies_.reserve(kMaxObjects + 1);
    return true;
}

bool EnvironmentModelSWC::onConfigure() {
    return port_scenario_config.isConnected() && port_ego_state.isConnected();
}

void EnvironmentModelSWC::onStep(float dt) {
    const auto& cfg = port_scenario_config.read();
    const auto& ego = port_ego_state.read();

    if (cfg.run_id != run_id_)            startRun(cfg, ego);
    else if (run_id_ != 0 && dt > 0.0f)   advance(ego, dt);

    publish(ego);
}

void EnvironmentModelSWC::onShutdown() {
    vehicles_.clear();
    bodies_.clear();
}

// ═══════════════════════════════════════════════════════════════════════════
//  Run Control
// ═══════════════════════════════════════════════════════════════════════════

void EnvironmentModelSWC::startRun(const ScenarioConfig& cfg, const EgoState& ego) {
    cfg_    = cfg;
    run_id_ = cfg.run_id;
    rng_.seed(cfg.seed);
    next_id_    = 1;
    time_       = 0.0f;
    next_spawn_ = 0.0f;
    actor_id_   = 0;
    event_timer_ = stand_time_ = 0.0f;
    vehicles_.clear();

    ego_driver_               = {};
    ego_driver_.desired_speed = cfg.speed_limit / 3.6f;
    ego_driver_.headway       = 1.5f;
    ego_driver_.min_gap       = 3.0f;

    road_.reset(cfg.curve_intensity, cfg.seed);
    road_.update(ego.world_y);
    route_.reset(cfg);
    cross_traffic_.reset(cfg.seed);
    pedestrians_.reset(cfg, route_, next_id_);

    // Road metres per vehicle: its own length plus a headway that shrinks with density.
    const float32 headway = 1.2f + 0.28f * static_cast<float32>(10 - std::clamp(cfg.traffic_density, 0, 10));
    const float32 spacing = 8.5f + cfg.speed_limit / 3.6f * headway;
    wanted_count_ = cfg.traffic_density <= 0 ? 0 :
        static_cast<size_t>(static_cast<float32>(kNumLanes) * (kWorldFront - kWorldRear) / spacing);
    wanted_count_ = std::min<size_t>(wanted_count_, kMaxObjects - 24);   // leave room for people and side roads

    observe(ego);
    if (cfg.type == ScenarioType::TRAFFIC_JAM) populateJam();
    else                                       populate();
}

void EnvironmentModelSWC::advance(const EgoState& ego, float32 dt) {
    time_ += dt;
    road_.update(ego.world_y);
    route_.update(ego.world_y, dt);
    observe(ego);

    if (cfg_.type == ScenarioType::EMERGENCY_BRAKE) directEmergencyBrake(dt);
    if (cfg_.type == ScenarioType::LANE_CHANGE)     directSlowVehicle(dt);

    for (Vehicle& v : vehicles_) {
        if (v.lane == kRampLane) considerMerge(v);
        else                     considerLaneChange(v, dt);
    }

    // Decide for everybody before anybody moves: all drivers react to the same instant.
    for (size_t i = 0; i < vehicles_.size(); ++i) {
        vehicles_[i].next_accel = acceleration(vehicles_[i], bodies_[i + 1], dt);
    }
    for (Vehicle& v : vehicles_) {
        const float32 speed = std::max(0.0f, v.speed + v.next_accel * dt);
        v.accel = (speed - v.speed) / dt;
        v.speed = speed;
        v.s    += speed * dt;
        moveLaterally(v, dt);

        const boolean standing = v.speed < 0.3f && v.accel < 0.3f;
        v.brake_light = standing || v.accel < (v.brake_light ? -0.4f : -0.8f);
    }

    removeDistant();
    observe(ego);

    const size_t others = vehicles_.size() + pedestrians_.count();
    cross_traffic_.update(route_.junctions(), bodies_, ego.world_y,
                          std::min<size_t>(14, kMaxObjects - std::min(others, kMaxObjects)), next_id_, dt);
    pedestrians_.update(route_, bodies_, next_id_, dt);
    updateRamps(dt);
    replenish(dt);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Perception
// ═══════════════════════════════════════════════════════════════════════════

/// Everybody sees the ego where it really is, half-way between two lanes included.
void EnvironmentModelSWC::observe(const EgoState& ego) {
    Body e;
    e.id          = 0;
    e.s           = ego.world_y;
    e.d           = ego.lane_x;
    e.speed       = ego.speed_kph / 3.6f;
    e.accel       = ego.accel;
    e.half_length = 0.5f * kEgoLength;
    e.half_width  = 0.5f * kEgoWidth;
    e.desired     = std::max(e.speed, cfg_.speed_limit / 3.6f);
    e.driver      = ego_driver_;

    // A lane is taken as soon as the ego, now or in the next second, would
    // touch the widest vehicle driving in its centre.
    constexpr float32 kReach   = 0.5f * kEgoWidth + 1.25f + 0.2f;
    constexpr float32 kHorizon = 1.2f;
    const float32 drift = ego.lateral_speed * kHorizon;
    const float32 left  = e.d + std::min(0.0f, drift) - kReach;
    const float32 right = e.d + std::max(0.0f, drift) + kReach;
    for (int lane = 0; lane <= kRampLane; ++lane) {
        if (laneCenter(lane) > left && laneCenter(lane) < right) e.lanes |= laneBit(lane);
    }
    e.claims = e.lanes;
    // Past the lane marking the signal refers to the lane being entered, not to the one after it.
    const int     signalled = nearestLane(e.d) + ego.indicator;
    const boolean arriving  = (e.d - laneCenter(nearestLane(e.d))) * static_cast<float32>(ego.indicator) < -0.3f;
    if (ego.indicator != 0 && !arriving && signalled >= 0 && signalled < kNumLanes) e.claims |= laneBit(signalled);

    bodies_.clear();
    bodies_.push_back(e);
    for (const Vehicle& v : vehicles_) bodies_.push_back(bodyOf(v));
}

Body EnvironmentModelSWC::bodyOf(const Vehicle& v) const {
    Body b;
    b.id          = v.id;
    b.s           = v.s;
    b.d           = v.d;
    b.speed       = v.speed;
    b.accel       = v.accel;
    b.half_length = 0.5f * v.length;
    b.half_width  = 0.5f * v.width;
    b.desired     = desiredSpeed(v);
    b.lanes       = laneBit(v.lane) | laneBit(v.target_lane);
    b.claims      = b.lanes | (v.wanted_lane >= 0 ? laneBit(v.wanted_lane) : 0u);
    b.driver      = v.driver;
    return b;
}

const Body* EnvironmentModelSWC::leaderIn(int lane, const Body& me) const {
    const Body* best = nullptr;
    for (const Body& b : bodies_) {
        if (b.id == me.id || !(b.lanes & laneBit(lane))) continue;
        if (b.s < me.s || (b.s == me.s && b.id < me.id)) continue;
        if (!best || b.s < best->s) best = &b;
    }
    return best;
}

const Body* EnvironmentModelSWC::followerIn(int lane, const Body& me) const {
    const Body* best = nullptr;
    for (const Body& b : bodies_) {
        if (b.id == me.id || !(b.lanes & laneBit(lane))) continue;
        if (b.s > me.s || (b.s == me.s && b.id > me.id)) continue;
        if (!best || b.s > best->s) best = &b;
    }
    return best;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Longitudinal Behaviour
// ═══════════════════════════════════════════════════════════════════════════

/// Stop-and-go waves: a speed pattern along the road that travels backwards.
float32 EnvironmentModelSWC::jamSpeed(float32 s, int lane) const {
    const float32 phase = kTwoPi * (s + kJamWaveSpeed * time_) / kJamWaveLength
                        + 0.12f + 0.25f * static_cast<float32>(lane - kEgoDefaultLane);
    return kJamTopSpeed * std::clamp(0.45f + 0.8f * std::sin(phase), 0.0f, 1.0f);
}

float32 EnvironmentModelSWC::desiredSpeed(const Vehicle& v) const {
    float32 v0 = v.driver.desired_speed;
    if (cfg_.type == ScenarioType::TRAFFIC_JAM)          v0 = std::min(v0, jamSpeed(v.s, v.lane));
    if (v.lane == kRampLane && v.front() < v.ramp_start) v0 = std::min(v0, 20.0f);
    if (v.role == Role::ESCORT)                          v0 = cfg_.speed_limit / 3.6f * 1.15f;

    if (cfg_.curve_intensity > 0.0f) {
        for (const float32 ahead : { 0.0f, 20.0f, 45.0f, 80.0f }) {
            const float32 curvature = std::fabs(road_.curvatureAt(v.s + ahead));
            if (curvature < 1e-4f) continue;
            v0 = std::min(v0, std::sqrt(kBendAccel / curvature + 2.0f * ahead));   // slow down at 1 m/s²
        }
    }
    return v0;
}

float32 EnvironmentModelSWC::acceleration(const Vehicle& v, const Body& me, float32 dt) const {
    const float32 speed = v.speed;
    const float32 v0    = me.desired;

    float32 a    = freeRoadAccel(speed, v0, v.driver);
    float32 safe = traffic::kNoLimit;

    const auto follow = [&](float32 gap, float32 lead_speed) {
        a    = std::min(a, followAccel(speed, v0, gap, lead_speed, v.driver));
        safe = std::min(safe, safeAccel(speed, gap, lead_speed, dt));
    };
    // Comes to rest half a metre before a point that must not be passed.
    const auto stopWithin = [&](float32 distance) {
        a    = std::min(a, followAccel(speed, v0, distance + v.driver.min_gap - 0.5f, 0.0f, v.driver));
        safe = std::min(safe, safeAccel(speed, distance + traffic::kSafetyMargin, 0.0f, dt));
    };

    // The ego that has just moved in ahead leaves a short gap: brake as hard as
    // the situation asks for, not as hard as the missing headway would.
    const Body&   ego     = egoBody();
    const float32 ego_gap = ego.rear() - me.front();
    const float32 needed_for_ego = requiredDecel(std::max(0.0f, speed - ego.speed), ego_gap - 1.5f);
    const auto yieldToEgo = [&](float32 limit) {
        a = std::min(a, std::max(followAccel(speed, v0, ego_gap, ego.speed, v.driver),
                                 -std::min(limit, 1.0f + 1.3f * needed_for_ego)));
    };

    // ─── Vehicles ahead, in every lane this vehicle occupies ───────────
    const Body* nearest = nullptr;
    for (int lane = 0; lane <= kRampLane; ++lane) {
        if (!(me.lanes & laneBit(lane))) continue;
        if (const Body* leader = leaderIn(lane, me)) {
            const float32 gap = leader->rear() - me.front();
            if (leader->id == 0 && ego.speed > 5.0f && ego.accel > -1.0f) {
                yieldToEgo(kLastResort);
                safe = std::min(safe, safeAccel(speed, gap, ego.speed, dt));
            } else {
                follow(gap, leader->speed);
            }
            if (!nearest || leader->rear() < nearest->rear()) nearest = leader;
        }
    }

    // ─── The ego signals that it wants to come over ────────────────────
    // Let it in if that is comfortable; once it has visibly started to move,
    // do so if it is possible at all. Whoever is too close drives past.
    if ((ego.claims & ~ego.lanes & me.lanes) && ego.s > v.s) {
        const boolean moving = std::fabs(ego.d - laneCenter(nearestLane(ego.d))) > 0.2f;
        const float32 limit  = moving ? kLastResort : kEaseOff;
        if (needed_for_ego < limit) yieldToEgo(limit);
    }

    // Areas to keep free when the queue ahead leaves no room behind them.
    const auto wouldBlock = [&](float32 from, float32 to) {
        return nearest && nearest->speed < 1.5f && nearest->accel < 0.3f &&
               nearest->rear() > from && nearest->rear() - to < v.length + 1.5f;
    };

    // ─── Traffic lights ────────────────────────────────────────────────
    for (const Junction& j : route_.junctions()) {
        const float32 to_line = j.stop_line_s - me.front();
        const boolean red     = j.state == TrafficLightState::RED;
        if (to_line <= 0.0f) {
            // Stopped just over the line: stay there rather than drive into crossing traffic.
            if (red && speed < 2.0f && to_line > -(Junction::kAreaBegin - 1.0f)) a = std::min(a, -3.0f);
            continue;
        }
        const float32 needed = requiredDecel(speed, to_line - 0.3f);
        const boolean stop   = red                                    ? needed < kLastResort
                             : j.state == TrafficLightState::YELLOW   ? needed < kComfortStop
                             : needed < kCourtesyStop && wouldBlock(j.stop_line_s, j.stop_line_s + Junction::kAreaEnd + 0.5f);
        if (stop) stopWithin(to_line - 0.5f);
    }

    // ─── Zebra crossings ───────────────────────────────────────────────
    for (const Zebra& z : route_.zebras()) {
        const float32 to_edge = z.s - Zebra::kHalfWidth - me.front();
        if (to_edge <= 0.0f) continue;
        const float32 to_stop = std::max(z.stopS() - me.front(), std::min(to_edge - 0.5f, 0.5f));
        const float32 needed  = requiredDecel(speed, to_stop);
        const boolean stop    = z.phase == Zebra::Phase::OCCUPIED ? needed < kLastResort
                              : z.phase == Zebra::Phase::REQUEST  ? needed < kCourtesyStop
                              : needed < kCourtesyStop && wouldBlock(z.stopS(), z.s + Zebra::kHalfWidth + 0.5f);
        if (stop) stopWithin(to_stop);
    }

    // ─── Acceleration lane ─────────────────────────────────────────────
    if (v.lane == kRampLane) {
        const float32 to_end = v.ramp_end - (v.changing() ? 1.0f : kRampRunway) - me.front();
        const float32 needed = requiredDecel(speed, to_end - 0.3f);
        if (to_end < 0.5f)       a = std::min(a, speed > 0.0f ? -3.0f : 0.0f);
        else if (needed > 3.0f)  a = std::min(a, -1.05f * needed);

        // Line up behind the vehicle ahead on the main road, without braking hard for it.
        if (!v.changing() && me.front() > v.ramp_start - 60.0f) {
            if (const Body* leader = leaderIn(kNumLanes - 1, me)) {
                a = std::min(a, std::max(-1.2f, followAccel(speed, v0, leader->rear() - me.front(), leader->speed, v.driver)));
            }
        }
    } else if (me.lanes & laneBit(kNumLanes - 1)) {
        // Let somebody in who drives along the acceleration lane just ahead.
        for (const Vehicle& r : vehicles_) {
            if (r.lane != kRampLane || r.changing() || r.front() < r.ramp_start - 40.0f) continue;
            if (r.s < v.s || r.s - v.s > 60.0f || r.speed < 0.5f * speed) continue;
            a = std::min(a, std::max(-1.2f, followAccel(speed, v0, r.rear() - me.front(), r.speed, v.driver)));
        }
    }

    // ─── Scenario actors ───────────────────────────────────────────────
    if (v.role == Role::BRAKING) a = std::min(a, -8.0f);
    if (v.role == Role::ESCORT) {
        a = std::min(a, 0.35f * (ego.s + v.escort_y - v.s) + 1.2f * (ego.speed - speed) + ego.accel);
    }

    a = std::clamp(a, v.accel - kMaxJerkDown * dt, v.accel + kMaxJerkUp * dt);
    return std::clamp(std::min(a, safe), -traffic::kMaxBrake, v.driver.max_accel);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Lane Changes (MOBIL)
// ═══════════════════════════════════════════════════════════════════════════

EnvironmentModelSWC::LaneChange
EnvironmentModelSWC::assess(const Vehicle& v, int target, float32 own_decel, float32 follower_decel) const {
    const Body me = bodyOf(v);

    const auto accelBehind = [](const Body& who, const Body* lead) {
        return lead ? followAccel(who.speed, who.desired, lead->rear() - who.front(), lead->speed, who.driver)
                    : freeRoadAccel(who.speed, who.desired, who.driver);
    };
    const auto collisionFree = [](const Body& behind, const Body& ahead) {
        return safeAccel(behind.speed, ahead.rear() - behind.front(), ahead.speed, 0.05f) >= 0.0f;
    };

    // Everybody counts who is in the target lane, moves into it from the other
    // side or signals to do so. Checking only the nearest would let a slow
    // vehicle that merely signals hide a fast one right behind it.
    for (const Body& b : bodies_) {
        if (b.id == me.id || !(b.claims & laneBit(target))) continue;
        if (b.rear() < me.front() + 1.5f && b.front() > me.rear() - 1.5f) return {};
        if (b.s > me.s) {
            if (accelBehind(me, &b) < -own_decel || !collisionFree(me, b)) return {};
        } else {
            const boolean is_ego = b.id == 0;
            const float32 limit  = is_ego ? std::min(follower_decel, 1.5f) : follower_decel;
            if (accelBehind(b, &me) < -limit || !collisionFree(b, me)) return {};
            // Never closer than one second in front of the ego.
            if (is_ego && me.rear() - b.front() < b.speed + 2.0f) return {};
        }
    }

    const Body* old_leader = leaderIn(v.lane, me);
    const Body* new_leader = leaderIn(target, me);
    float32 others = 0.0f;
    if (const Body* follower = followerIn(target, me)) {
        others += accelBehind(*follower, &me) - accelBehind(*follower, new_leader);
    }
    if (const Body* follower = followerIn(v.lane, me)) {
        others += accelBehind(*follower, old_leader) - accelBehind(*follower, &me);
    }

    LaneChange result;
    result.safe      = true;
    result.incentive = accelBehind(me, new_leader) - accelBehind(me, old_leader) + v.driver.politeness * others;
    return result;
}

/// Lane changes have to be finished before a stop line, and nobody squeezes in
/// between the ego and the vehicle it is following in a staged event.
boolean EnvironmentModelSWC::laneChangeAllowedHere(const Vehicle& v, int target) const {
    const float32 end = v.front() + 0.8f * traffic::lateralMoveLength(v.speed, kLaneWidth, v.driver);
    for (const Junction& j : route_.junctions()) {
        if (v.rear() < j.stop_line_s + Junction::kAreaEnd && end > j.stop_line_s - 5.0f) return false;
    }
    for (const Zebra& z : route_.zebras()) {
        if (v.rear() < z.s + Zebra::kHalfWidth && end > z.stopS() - 5.0f) return false;
    }
    if (cfg_.type == ScenarioType::EMERGENCY_BRAKE && actor_id_ != 0 && (egoBody().lanes & laneBit(target))) {
        const float32 y = v.s - egoBody().s;
        if (y > -10.0f && y < 90.0f) return false;
    }
    return true;
}

void EnvironmentModelSWC::considerLaneChange(Vehicle& v, float32 dt) {
    if (v.changing()) return;
    v.cooldown      -= dt;
    v.next_decision -= dt;

    if (v.role != Role::FREE) { v.wanted_lane = -1; return; }

    if (v.wanted_lane >= 0) {
        v.signal_time -= dt;
        if (v.signal_time > 0.0f) return;
        const int target = v.wanted_lane;
        const LaneChange change = assess(v, target, 2.0f, 2.0f);
        if (change.safe && change.incentive > -0.15f && laneChangeAllowedHere(v, target)) {
            beginLaneChange(v, target);
        } else {
            v.wanted_lane = -1;
            v.cooldown    = rng_.uniform(1.5f, 3.5f);
        }
        return;
    }

    if (v.cooldown > 0.0f || v.next_decision > 0.0f || v.speed < kMinChangeSpeed) return;
    v.next_decision = rng_.uniform(0.25f, 0.5f);

    // Traffic on the slow lane makes room for a vehicle that wants to join.
    const boolean ramp_ahead = v.lane == kNumLanes - 1 &&
        std::any_of(vehicles_.begin(), vehicles_.end(), [&v](const Vehicle& r) {
            return r.lane == kRampLane && !r.changing() && r.s > v.s - 5.0f && r.s < v.s + 90.0f;
        });

    int     best      = -1;
    float32 best_gain = v.driver.threshold;
    for (const int target : { v.lane - 1, v.lane + 1 }) {
        if (target < (isHeavy(v.class_id) ? 2 : 0) || target >= kNumLanes) continue;
        const LaneChange change = assess(v, target, 2.0f, 2.0f);
        if (!change.safe || !laneChangeAllowedHere(v, target)) continue;
        const float32 keep_right = target > v.lane ? (v.lane < v.driver.home_lane ? 0.3f : -0.15f)
                                                   : (ramp_ahead ? 0.5f : -0.2f);
        if (change.incentive + keep_right > best_gain) {
            best_gain = change.incentive + keep_right;
            best      = target;
        }
    }
    if (best >= 0) {
        v.wanted_lane = best;
        v.signal_time = kSignalAhead * rng_.uniform(0.8f, 1.3f);
        bodies_[static_cast<size_t>(&v - vehicles_.data()) + 1].claims |= laneBit(best);
    }
}

/// Gap acceptance on the acceleration lane, less picky the closer its end comes.
void EnvironmentModelSWC::considerMerge(Vehicle& v) {
    if (v.changing() || v.rear() < v.ramp_start) return;

    const float32 needed = std::max(1.1f * v.speed * v.driver.change_time,
                                    traffic::lateralMoveLength(0.0f, kLaneWidth, v.driver)) + 3.0f;
    if (v.ramp_end - v.front() < needed) return;

    const float32 urgency = std::clamp((v.s - v.ramp_start) / (v.ramp_end - v.ramp_start - 100.0f), 0.0f, 1.0f);
    const float32 decel   = 0.8f + 2.0f * urgency;
    if (assess(v, kNumLanes - 1, decel, decel).safe) beginLaneChange(v, kNumLanes - 1);
}

void EnvironmentModelSWC::beginLaneChange(Vehicle& v, int target) {
    v.target_lane = target;
    v.wanted_lane = -1;
    v.progress    = 0.0f;
    v.from_d      = v.d;
    v.to_d        = laneCenter(target) + v.driver.lane_offset;
    // Visible to everybody who decides later in the same cycle.
    bodies_[static_cast<size_t>(&v - vehicles_.data()) + 1] = bodyOf(v);
}

void EnvironmentModelSWC::moveLaterally(Vehicle& v, float32 dt) {
    float32 d = v.d;
    if (v.changing()) {
        // Wheels only roll forward: a slow vehicle needs distance, a standing one stays where it is.
        const float32 offset = std::max(0.1f, std::fabs(v.to_d - v.from_d));
        v.progress += dt * std::min(1.0f / v.driver.change_time,
                                    v.driver.max_slope * v.speed / (offset * traffic::kBlendPeakSlope));
        d = v.from_d + (v.to_d - v.from_d) * traffic::blend(std::min(v.progress, 1.0f));
        if (v.progress >= 1.0f) {
            v.lane     = v.target_lane;
            v.cooldown = rng_.uniform(4.0f, 9.0f);
        }
    } else if (v.lane == kRampLane) {
        d = Ramp::centre(v.ramp_start, v.s);
    }
    v.lateral_speed = (d - v.d) / dt;
    v.d             = d;
    if (v.speed > 0.3f) v.yaw = std::atan2(v.lateral_speed, v.speed);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Population
// ═══════════════════════════════════════════════════════════════════════════

EnvironmentModelSWC::Vehicle EnvironmentModelSWC::makeVehicle(ObjectClass class_id) {
    const float32 limit = cfg_.speed_limit / 3.6f;
    Vehicle v;
    v.id       = next_id_++;
    v.class_id = class_id;
    v.variant  = rng_.bits();
    v.cooldown = rng_.uniform(1.0f, 6.0f);

    Driver& p = v.driver;
    p.politeness = rng_.uniform(0.1f, 0.5f);
    p.threshold  = rng_.uniform(0.1f, 0.25f);
    p.min_gap    = rng_.uniform(1.8f, 2.6f);
    switch (class_id) {
        case ObjectClass::TRUCK:
        case ObjectClass::BUS: {
            const boolean truck = class_id == ObjectClass::TRUCK;
            v.length = truck ? 12.0f : 11.5f;
            v.width  = 2.5f;
            v.height = truck ? 3.6f : 3.1f;
            p.desired_speed = std::min(limit * rng_.uniform(0.86f, 0.96f), (truck ? 24.0f : 27.0f) * rng_.uniform(0.95f, 1.05f));
            p.max_accel     = rng_.uniform(0.9f, 1.2f);
            p.comfort_decel = rng_.uniform(1.6f, 2.0f);
            p.headway       = rng_.uniform(1.6f, 2.1f);
            p.min_gap       = rng_.uniform(2.4f, 3.2f);
            p.change_time   = rng_.uniform(3.8f, 4.3f);
            p.max_slope     = 0.10f;   // a long vehicle swings its tail out if it turns more sharply
            p.home_lane     = 3;
            break;
        }
        case ObjectClass::BIKE:
            v.length = 2.2f; v.width = 0.8f; v.height = 1.6f;
            p.desired_speed = limit * rng_.uniform(0.95f, 1.12f);
            p.max_accel     = rng_.uniform(1.8f, 2.4f);
            p.comfort_decel = rng_.uniform(2.0f, 2.6f);
            p.headway       = rng_.uniform(1.1f, 1.5f);
            p.change_time   = rng_.uniform(3.0f, 3.4f);
            break;
        default:
            v.length = rng_.uniform(4.2f, 4.8f);
            v.width  = rng_.uniform(1.78f, 1.92f);
            v.height = rng_.uniform(1.42f, 1.62f);
            p.desired_speed = limit * rng_.uniform(0.82f, 1.10f);
            p.max_accel     = rng_.uniform(1.4f, 2.0f);
            p.comfort_decel = rng_.uniform(1.8f, 2.4f);
            p.headway       = rng_.uniform(1.1f, 1.7f);
            p.change_time   = rng_.uniform(3.1f, 3.8f);
            p.lane_offset   = rng_.uniform(-0.12f, 0.12f);
            break;
    }
    if (!isHeavy(class_id)) {
        const float32 pace = p.desired_speed / limit;
        p.home_lane = pace > 1.03f ? 1 : pace > 0.94f ? 2 : 3;
    }
    v.speed = p.desired_speed;
    return v;
}

EnvironmentModelSWC::Vehicle EnvironmentModelSWC::makeRandomVehicle() {
    const float32 r = rng_.uniform(0.0f, 1.0f);
    Vehicle v = makeVehicle(r < 0.74f ? ObjectClass::CAR : r < 0.85f ? ObjectClass::TRUCK
                          : r < 0.91f ? ObjectClass::BUS : ObjectClass::BIKE);
    int lane;
    if (isHeavy(v.class_id))              lane = rng_.chance(0.75f) ? 3 : 2;
    else if (cfg_.speed_limit < 70.0f)    lane = rng_.index(kNumLanes);   // in town every lane is as good as the other
    else                                  lane = std::clamp(v.driver.home_lane - rng_.index(2), 0, kNumLanes - 1);
    if (cfg_.speed_limit < 70.0f && !isHeavy(v.class_id)) v.driver.home_lane = std::max(1, lane);
    setLane(v, lane);
    return v;
}

void EnvironmentModelSWC::setLane(Vehicle& v, int lane) {
    v.lane = v.target_lane = lane;
    v.d    = laneCenter(lane) + v.driver.lane_offset;
}

/// A new vehicle must fit in: nobody, the new driver included, has to brake
/// harder than `comfort` because of it, and most of the usual headway is there
/// even if the vehicle ahead is the faster one. Around the ego that is at least
/// a second, however pushy the driver.
boolean EnvironmentModelSWC::placementOk(const Vehicle& v, float32 comfort) const {
    const Body me = bodyOf(v);

    const auto fits = [comfort](const Body& behind, const Body& ahead) {
        const float32 gap  = ahead.rear() - behind.front();
        const float32 free = std::min(0.0f, freeRoadAccel(behind.speed, behind.desired, behind.driver));
        const boolean beside_ego = behind.id == 0 || ahead.id == 0;
        if (beside_ego && gap < 2.5f + std::min(behind.speed, ahead.speed) +
                                1.5f * std::max(0.0f, behind.speed - ahead.speed)) return false;
        return gap > behind.driver.min_gap + 0.8f * behind.driver.headway * behind.speed &&
               safeAccel(behind.speed, gap, ahead.speed, 0.05f) >= 0.0f &&
               followAccel(behind.speed, behind.desired, gap, ahead.speed, behind.driver) >= free - comfort;
    };
    for (int lane = 0; lane <= kRampLane; ++lane) {
        if (!(me.lanes & laneBit(lane))) continue;
        const Body* leader   = leaderIn(lane, me);
        const Body* follower = followerIn(lane, me);
        if (leader && !fits(me, *leader)) return false;
        if (follower && !fits(*follower, me)) return false;
    }

    for (const Junction& j : route_.junctions()) {
        if (me.front() > j.stop_line_s - 1.0f && me.rear() < j.stop_line_s + Junction::kAreaEnd + 1.0f) return false;
        if (j.state != TrafficLightState::GREEN && me.front() < j.stop_line_s &&
            requiredDecel(v.speed, j.stop_line_s - 1.0f - me.front()) > 1.5f) return false;
    }
    for (const Zebra& z : route_.zebras()) {
        if (me.front() > z.stopS() - 1.0f && me.rear() < z.s + Zebra::kHalfWidth + 1.0f) return false;
        if (z.phase != Zebra::Phase::IDLE && me.front() < z.stopS() &&
            requiredDecel(v.speed, z.stopS() - 1.0f - me.front()) > 1.5f) return false;
    }
    return true;
}

boolean EnvironmentModelSWC::add(Vehicle v, float32 comfort) {
    if (objectCount() >= kMaxObjects || !placementOk(v, comfort)) return false;
    bodies_.push_back(bodyOf(v));
    vehicles_.push_back(std::move(v));
    return true;
}

size_t EnvironmentModelSWC::objectCount() const {
    return vehicles_.size() + cross_traffic_.count() + pedestrians_.count();
}

/// Traffic at the start of a run. The view the scenario needs comes first,
/// everything else is filled in at random wherever it fits.
void EnvironmentModelSWC::populate() {
    const float32 ego_s = egoBody().s;

    float32 clear_until = 0.0f;   // the ego's own lane is kept free up to here
    switch (cfg_.type) {
        case ScenarioType::EMERGENCY_BRAKE:
            stageEmergencyBrake();
            break;
        case ScenarioType::LANE_CHANGE: {
            Vehicle truck = makeVehicle(ObjectClass::TRUCK);
            truck.driver.desired_speed = cfg_.speed_limit / 3.6f * rng_.uniform(0.55f, 0.60f);
            truck.speed = truck.driver.desired_speed;
            truck.role  = Role::SLOW;
            truck.s     = ego_s + rng_.uniform(112.0f, 128.0f);
            setLane(truck, kEgoDefaultLane);
            actor_id_   = truck.id;
            clear_until = truck.s;
            bodies_.push_back(bodyOf(truck));
            vehicles_.push_back(truck);
            break;
        }
        case ScenarioType::PEDESTRIAN_CROSSING:
            clear_until = ego_s + 110.0f;
            break;
        case ScenarioType::INTERSECTION:
            clear_until = ego_s + 175.0f;
            break;
        case ScenarioType::HIGHWAY_MERGE:
            for (const Ramp& r : route_.ramps()) {
                if (r.start_s > ego_s + 100.0f) break;
                addRampVehicle(r, r.start_s + 40.0f, 24.0f);
                addRampVehicle(r, r.start_s - 15.0f, 20.0f);
                addRampVehicle(r, r.start_s - 75.0f, 19.0f);
            }
            break;
        default:
            break;
    }

    for (int tries = 0; tries < 3000 && vehicles_.size() < wanted_count_; ++tries) {
        Vehicle v = makeRandomVehicle();
        v.s       = ego_s + rng_.uniform(-72.0f, 250.0f);
        if (v.lane == kEgoDefaultLane && v.s > ego_s && v.s < clear_until) continue;
        // The way past the slow vehicle stays open for a start.
        if (cfg_.type == ScenarioType::LANE_CHANGE && v.lane == kEgoDefaultLane - 1 &&
            v.s > ego_s - 60.0f && v.s < ego_s + 200.0f) continue;
        // Nobody ahead may slow the vehicles down that have to stay next to the ego.
        if (cfg_.type == ScenarioType::EMERGENCY_BRAKE && v.s > ego_s && v.s < ego_s + 150.0f) {
            if (isHeavy(v.class_id)) continue;
            v.driver.desired_speed = std::max(v.driver.desired_speed, 1.02f * egoBody().speed);
            v.speed                = v.driver.desired_speed;
        }
        add(std::move(v), 0.3f);
    }
}

/// Dense queues in all lanes. The object list is limited, so the spacing opens
/// up beyond the first hundred metres, where perspective hides it. That leaves
/// enough vehicles to fill the last lane up to the rear as well.
void EnvironmentModelSWC::populateJam() {
    const float32 ego_s = egoBody().s;
    for (int lane = 0; lane < kNumLanes; ++lane) {
        float32 front_limit = ego_s + rng_.uniform(238.0f, 252.0f);
        while (vehicles_.size() < kJamVehicles) {
            Vehicle v = makeRandomVehicle();
            if (isHeavy(v.class_id) && lane < 2) continue;
            setLane(v, lane);
            v.s     = front_limit - 0.5f * v.length;
            v.speed = jamSpeed(v.s, lane);

            const float32 gap = v.driver.min_gap + v.driver.headway * v.speed + rng_.uniform(0.3f, 2.5f);
            if (lane == kEgoDefaultLane && v.s > ego_s && v.rear() < ego_s + 0.5f * kEgoLength + 5.0f + 1.3f * egoBody().speed) {
                front_limit = ego_s - 0.5f * kEgoLength - gap;   // continue behind the ego
                continue;
            }
            const float32 y = v.s - ego_s;
            if (y < -40.0f) break;
            if (add(v, 1.5f)) front_limit = v.rear() - gap - (y > 105.0f ? rng_.uniform(20.0f, 34.0f) : 0.0f);
            else              front_limit -= 1.0f;
        }
    }
}

void EnvironmentModelSWC::removeDistant() {
    const float32 ego_s = egoBody().s;
    vehicles_.erase(std::remove_if(vehicles_.begin(), vehicles_.end(), [ego_s](const Vehicle& v) {
        return v.s < ego_s + kWorldRear || v.s > ego_s + kWorldFront;
    }), vehicles_.end());
}

/// Keeps the number of vehicles up. New ones enter where nobody looks: those
/// the ego catches up with far ahead, those that catch up with it from behind.
void EnvironmentModelSWC::replenish(float32 dt) {
    next_spawn_ -= dt;
    if (next_spawn_ > 0.0f) return;
    next_spawn_ = 0.12f;

    if (cfg_.type == ScenarioType::TRAFFIC_JAM) { replenishJam(); return; }

    const size_t on_road = static_cast<size_t>(std::count_if(vehicles_.begin(), vehicles_.end(),
        [](const Vehicle& v) { return v.lane != kRampLane; }));
    if (on_road >= wanted_count_) return;

    const Body& ego = egoBody();
    Vehicle v = makeRandomVehicle();
    const float32 closing = v.driver.desired_speed - ego.speed;
    const boolean behind  = closing > 0.8f || (closing > -0.8f && rng_.chance(0.5f));
    v.s = ego.s + (behind ? rng_.uniform(kSpawnRearMin, kSpawnRearMax) : rng_.uniform(kSpawnFrontMin, kSpawnFrontMax));

    if (add(v, 0.6f)) return;
    // Not at its own pace, but perhaps at the pace of the vehicle ahead.
    if (const Body* leader = leaderIn(v.lane, bodyOf(v))) {
        if (leader->speed + 1.0f < v.speed && leader->speed > 3.0f) {
            v.speed = leader->speed + 1.0f;
            add(v, 0.6f);
        }
    }
}

void EnvironmentModelSWC::replenishJam() {
    const float32 ego_s = egoBody().s;
    for (int lane = 0; lane < kNumLanes; ++lane) {
        float32 first = kWorldRear, last = kWorldFront;
        for (const Vehicle& v : vehicles_) {
            if (v.lane != lane && v.target_lane != lane) continue;
            first = std::max(first, v.s - ego_s);
            last  = std::min(last,  v.s - ego_s);
        }
        const boolean ahead  = first < 205.0f;
        const boolean behind = !ahead && last > -40.0f;
        if ((!ahead && !behind) || vehicles_.size() >= kJamVehicles) continue;

        Vehicle v = makeRandomVehicle();
        if (isHeavy(v.class_id) && lane < 2) continue;
        setLane(v, lane);
        v.s     = ego_s + (ahead ? rng_.uniform(kSpawnFrontMin, kSpawnFrontMax) : rng_.uniform(kSpawnRearMin, kSpawnRearMax));
        v.speed = std::max(jamSpeed(v.s, lane), behind ? 4.0f : 0.0f);
        add(std::move(v), 1.0f);
    }
}

// ─── On-ramps ──────────────────────────────────────────────────────────────

/// Vehicles start where the ramp comes into view, always well ahead of the ego
/// and early enough to reach the acceleration lane at about the same time.
void EnvironmentModelSWC::updateRamps(float32 dt) {
    const float32 ego_s = egoBody().s;
    for (Ramp& r : route_.ramps()) {
        const float32 y = r.start_s - ego_s;
        r.next_arrival -= dt;
        if (y < kRampReach + 100.0f || y > kRampReach + 255.0f || r.next_arrival > 0.0f) continue;
        if (addRampVehicle(r, r.start_s - kRampReach, rng_.uniform(18.0f, 20.0f)))
            r.next_arrival = rng_.uniform(2.2f, 4.2f);
    }
}

boolean EnvironmentModelSWC::addRampVehicle(const Ramp& ramp, float32 s, float32 speed) {
    Vehicle v = makeVehicle(rng_.chance(0.88f) ? ObjectClass::CAR : ObjectClass::BIKE);
    v.driver.lane_offset = 0.0f;
    v.driver.max_accel   = rng_.uniform(2.2f, 2.7f);   // an acceleration lane is there to be used
    v.driver.change_time = rng_.uniform(2.9f, 3.2f);
    v.driver.max_slope   = 0.25f;
    v.driver.headway     = rng_.uniform(1.0f, 1.3f);
    v.lane = v.target_lane = kRampLane;
    v.ramp_start = ramp.start_s;
    v.ramp_end   = ramp.end_s;
    v.s     = s;
    v.d     = Ramp::centre(ramp.start_s, s);
    v.speed = speed;
    v.yaw   = std::atan2(Ramp::centre(ramp.start_s, s + 1.0f) - v.d, 1.0f);
    return add(std::move(v), 1.0f);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Scenario Direction
// ═══════════════════════════════════════════════════════════════════════════

EnvironmentModelSWC::Vehicle* EnvironmentModelSWC::find(uint32 id) {
    if (id == 0) return nullptr;
    const auto it = std::find_if(vehicles_.begin(), vehicles_.end(), [id](const Vehicle& v) { return v.id == id; });
    return it == vehicles_.end() ? nullptr : &*it;
}

void EnvironmentModelSWC::releaseActors() {
    actor_id_ = 0;
    for (Vehicle& v : vehicles_) {
        if (v.role == Role::FREE) continue;
        v.role     = Role::FREE;
        v.cooldown = rng_.uniform(2.0f, 5.0f);
    }
}

/// One car ahead, one on either side: the only way out is the brake.
void EnvironmentModelSWC::stageEmergencyBrake() {
    const Body ego = egoBody();
    const auto place = [&](int lane, float32 y, Role role) {
        Vehicle v = makeVehicle(ObjectClass::CAR);
        v.role     = role;
        v.escort_y = y;
        v.speed    = ego.speed;
        v.s        = ego.s + y;
        setLane(v, lane);
        if (role == Role::LEAD) {
            v.driver.desired_speed = std::max(ego.speed, 5.0f);
            v.s      += 0.5f * v.length;
            actor_id_ = v.id;
        }
        bodies_.push_back(bodyOf(v));
        vehicles_.push_back(v);
    };
    place(kEgoDefaultLane,     0.5f * kEgoLength + 1.8f * std::max(ego.speed, 5.0f), Role::LEAD);
    place(kEgoDefaultLane - 1, rng_.uniform(0.5f, 3.0f),   Role::ESCORT);
    place(kEgoDefaultLane + 1, rng_.uniform(-3.0f, -0.5f), Role::ESCORT);
    event_timer_ = 6.0f;
}

/// Vehicles that happen to drive next to the ego stay there until the event is over.
void EnvironmentModelSWC::recruitEscorts() {
    const Body& ego  = egoBody();
    const int   lane = nearestLane(ego.d);
    for (const int side : { lane - 1, lane + 1 }) {
        Vehicle* best = nullptr;
        for (Vehicle& v : vehicles_) {
            if (v.lane != side || v.changing() || v.role != Role::FREE || std::fabs(v.s - ego.s) > 40.0f) continue;
            if (!best || std::fabs(v.s - ego.s) < std::fabs(best->s - ego.s)) best = &v;
        }
        if (!best) continue;
        best->role        = Role::ESCORT;
        best->wanted_lane = -1;
        best->escort_y    = std::clamp(best->s - ego.s, -3.0f, 3.0f);
    }
}

void EnvironmentModelSWC::directEmergencyBrake(float32 dt) {
    constexpr float32 kPreparation = 7.0f;    // [s]
    constexpr float32 kStandstill  = 4.0f;    // [s]

    const Body& ego  = egoBody();
    Vehicle*    lead = find(actor_id_);

    if (lead && lead->role == Role::BRAKING) {
        if (lead->speed > 0.0f) return;
        stand_time_ += dt;
        if (stand_time_ >= kStandstill) {
            releaseActors();
            event_timer_ = rng_.uniform(20.0f, 25.0f);
        }
        return;
    }
    if (actor_id_ != 0 && (!lead || lead->s < ego.s || !(ego.lanes & laneBit(lead->lane)))) {
        releaseActors();      // the ego left the stage, start over with whoever leads it now
        lead = nullptr;
    }

    event_timer_ -= dt;
    if (event_timer_ > kPreparation) return;

    if (!lead) {
        const Body* leader = leaderIn(nearestLane(ego.d), ego);
        lead = leader && leader->rear() - ego.front() < 120.0f ? find(leader->id) : nullptr;
        if (!lead || lead->changing()) return;
        lead->role        = Role::LEAD;
        lead->wanted_lane = -1;
        lead->driver.desired_speed = std::min(lead->driver.desired_speed, 0.92f * cfg_.speed_limit / 3.6f);
        actor_id_ = lead->id;
        recruitEscorts();
        event_timer_ = std::max(event_timer_, 3.0f);
    }
    if (event_timer_ > 0.0f || ego.speed < 8.0f || lead->speed < 8.0f) return;

    // Close enough to matter, far enough to be avoidable.
    const float32 time_gap = (lead->rear() - ego.front()) / ego.speed;
    if (time_gap > 1.2f && time_gap < (event_timer_ > -8.0f ? 2.8f : 4.5f) && ego.speed < lead->speed + 3.0f) {
        lead->role  = Role::BRAKING;
        stand_time_ = 0.0f;
    }
}

/// Puts the next slow vehicle into the ego's lane once the previous one is overtaken.
void EnvironmentModelSWC::directSlowVehicle(float32 dt) {
    const Body& ego = egoBody();
    if (actor_id_ != 0) {
        Vehicle* slow = find(actor_id_);
        if (slow && slow->s > ego.s - 12.0f) {
            // The ego has left its lane long before getting there: no obstacle any more.
            if (slow->lane == nearestLane(ego.d) || slow->s < ego.s + 150.0f) return;
            slow->role                 = Role::FREE;
            slow->driver.desired_speed = cfg_.speed_limit / 3.6f * (isHeavy(slow->class_id) ? 0.75f : 0.95f);
        }
        actor_id_    = 0;
        event_timer_ = rng_.uniform(3.0f, 6.0f);
    }
    event_timer_ -= dt;
    if (event_timer_ > 0.0f) return;

    // Trucks keep to the two right-hand lanes. If the ego stays further left
    // for long, a dawdling car has to do.
    const int     lane  = nearestLane(ego.d);
    const boolean truck = lane >= 2;
    if (!truck && event_timer_ > -8.0f) return;

    Vehicle v = makeVehicle(truck ? ObjectClass::TRUCK : ObjectClass::CAR);
    v.driver.desired_speed = cfg_.speed_limit / 3.6f * rng_.uniform(0.55f, 0.60f);
    v.speed = v.driver.desired_speed;
    v.role  = Role::SLOW;
    v.s     = ego.s + rng_.uniform(kSpawnFrontMin, kSpawnFrontMax);
    setLane(v, lane);
    const uint32  id    = v.id;
    const float32 speed = v.speed;
    if (add(std::move(v), 1.0f)) {
        actor_id_ = id;
        return;
    }
    if (event_timer_ > -3.0f) return;

    // Traffic as fast as the ego can keep the space ahead occupied for minutes.
    // Then somebody who is already there loses speed, preferably a truck or bus.
    Vehicle* best = nullptr;
    for (Vehicle& other : vehicles_) {
        const float32 ahead = other.s - ego.s;
        if (other.lane != lane || other.changing() || other.role != Role::FREE || ahead < 130.0f || ahead > kSpawnFrontMax) continue;
        const auto rank = [](const Vehicle& x) { return x.s + (isHeavy(x.class_id) ? 1000.0f : 0.0f); };
        if (!best || rank(other) > rank(*best)) best = &other;
    }
    if (best) {
        best->role                 = Role::SLOW;
        best->driver.desired_speed = speed;
        actor_id_                  = best->id;
    }
}

// ═══════════════════════════════════════════════════════════════════════════
//  Output
// ═══════════════════════════════════════════════════════════════════════════

void EnvironmentModelSWC::publish(const EgoState& ego) {
    port_road_geometry.write(road_.geometry());
    port_road_features.write(route_.features(ego.world_y));

    ObjectList list;
    for (const Vehicle& v : vehicles_) {
        if (list.count >= kMaxObjects) break;
        ObjectData& o   = list.objects[list.count++];
        o.id            = v.id;
        o.class_id      = v.class_id;
        o.variant       = v.variant;
        o.s             = v.s;
        o.d             = v.d;
        o.y             = v.s - ego.world_y;
        o.x             = v.d - ego.lane_x;
        o.length        = v.length;
        o.width         = v.width;
        o.height        = v.height;
        o.yaw           = v.yaw;
        o.speed         = v.speed;
        o.lateral_speed = v.lateral_speed;
        o.accel         = v.accel;
        o.lane          = v.lane;
        o.target_lane   = v.target_lane;
        o.braking       = v.brake_light;

        const int heading_for = v.changing() ? v.target_lane : v.wanted_lane;
        if (heading_for >= 0)                                             o.indicator = heading_for < v.lane ? -1 : 1;
        else if (v.lane == kRampLane && v.front() > v.ramp_start - 30.0f) o.indicator = -1;
    }
    cross_traffic_.publish(list, ego.world_y, ego.lane_x);
    pedestrians_.publish(list, ego.world_y, ego.lane_x);
    list.is_valid = true;
    port_object_list.write(list);
}

} // namespace adas
