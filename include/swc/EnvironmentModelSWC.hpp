#ifndef ADAS_SWC_ENVIRONMENT_MODEL_SWC_HPP
#define ADAS_SWC_ENVIRONMENT_MODEL_SWC_HPP

/**
 * @file EnvironmentModelSWC.hpp
 * @brief The world around the ego vehicle: road, installations and traffic.
 *
 * Main-road vehicles follow the Intelligent Driver Model, change lanes by the
 * MOBIL rule and treat the ego vehicle like any other vehicle. A collision-free
 * speed bound (traffic::safeAccel) sits on top of every driver decision.
 *
 * Integration is semi-implicit, so the published velocities are the displacement
 * of the last cycle divided by its duration. Positions are 32-bit floats that grow
 * with every kilometre: a scenario held for hours loses precision (0.5 m/s in ds/dt
 * after about 130 km), every new run starts at zero again.
 */

#include "core/ComponentBase.hpp"
#include "core/Port.hpp"
#include "data/DataModels.hpp"
#include "world/RoadModel.hpp"
#include "world/TrafficCrossing.hpp"
#include "world/TrafficModel.hpp"
#include "world/TrafficPedestrians.hpp"
#include "world/TrafficRoute.hpp"
#include <vector>

namespace adas {

class EnvironmentModelSWC : public ComponentBase {
public:
    EnvironmentModelSWC();

    // ─── Ports ─────────────────────────────────────────────────────────
    SenderPort<RoadGeometry>     port_road_geometry;
    SenderPort<RoadFeatures>     port_road_features;
    SenderPort<ObjectList>       port_object_list;
    ReceiverPort<EgoState>       port_ego_state;
    ReceiverPort<ScenarioConfig> port_scenario_config;

protected:
    bool onInit() override;
    bool onConfigure() override;
    void onStep(float dt) override;
    void onShutdown() override;

private:
    /// Vehicles that play a part in the scenario instead of driving freely.
    enum class Role : uint8 {
        FREE,
        LEAD,      ///< Drives ahead of the ego, will brake
        BRAKING,   ///< Emergency braking to a standstill, then standing
        ESCORT,    ///< Stays alongside the ego
        SLOW       ///< The obstacle to overtake
    };

    struct Vehicle {
        uint32      id       = 0;
        ObjectClass class_id = ObjectClass::CAR;
        uint32      variant  = 0;
        float32     length = 4.5f, width = 1.85f, height = 1.5f;
        traffic::Driver driver;

        float32 s = 0.0f, d = 0.0f;
        float32 speed = 0.0f, accel = 0.0f, lateral_speed = 0.0f, yaw = 0.0f;
        float32 next_accel  = 0.0f;          ///< Decided for the current cycle, not applied yet [m/s²]
        boolean brake_light = false;

        int     lane = 0, target_lane = 0;   ///< Differ while moving across
        float32 progress = 0.0f;             ///< Of the lane change, 0 → 1
        float32 from_d = 0.0f, to_d = 0.0f;
        int     wanted_lane   = -1;          ///< Signalling, not moving yet
        float32 signal_time   = 0.0f;        ///< Until the wheel is turned [s]
        float32 cooldown      = 0.0f;        ///< Until the next lane change is considered [s]
        float32 next_decision = 0.0f;        ///< [s]

        float32 ramp_start = 0.0f, ramp_end = 0.0f;   ///< Valid while lane == kRampLane

        Role    role      = Role::FREE;
        float32 escort_y  = 0.0f;            ///< ESCORT: position relative to the ego [m]

        boolean changing() const { return lane != target_lane; }
        float32 front() const { return s + 0.5f * length; }
        float32 rear()  const { return s - 0.5f * length; }
    };

    struct LaneChange {
        boolean safe      = false;
        float32 incentive = 0.0f;            ///< MOBIL: own gain + politeness * others' gain [m/s²]
    };

    // ─── Run control ───────────────────────────────────────────────────
    void startRun(const ScenarioConfig& cfg, const EgoState& ego);
    void advance(const EgoState& ego, float32 dt);
    void publish(const EgoState& ego);

    // ─── Perception: who occupies which lane ───────────────────────────
    void observe(const EgoState& ego);
    traffic::Body        bodyOf(const Vehicle& v) const;
    const traffic::Body* leaderIn(int lane, const traffic::Body& me) const;
    const traffic::Body* followerIn(int lane, const traffic::Body& me) const;
    const traffic::Body& egoBody() const { return bodies_.front(); }

    // ─── Longitudinal behaviour ────────────────────────────────────────
    float32 desiredSpeed(const Vehicle& v) const;
    float32 jamSpeed(float32 s, int lane) const;
    float32 acceleration(const Vehicle& v, const traffic::Body& me, float32 dt) const;

    // ─── Lane changes ──────────────────────────────────────────────────
    void       considerLaneChange(Vehicle& v, float32 dt);
    void       considerMerge(Vehicle& v);
    LaneChange assess(const Vehicle& v, int target, float32 own_decel, float32 follower_decel) const;
    boolean    laneChangeAllowedHere(const Vehicle& v, int target) const;
    void       beginLaneChange(Vehicle& v, int target);
    void       moveLaterally(Vehicle& v, float32 dt);

    // ─── Population ────────────────────────────────────────────────────
    Vehicle makeVehicle(ObjectClass class_id);
    Vehicle makeRandomVehicle();
    void    setLane(Vehicle& v, int lane);
    boolean placementOk(const Vehicle& v, float32 comfort) const;
    boolean add(Vehicle v, float32 comfort);
    size_t  objectCount() const;
    void    populate();
    void    populateJam();
    void    replenish(float32 dt);
    void    replenishJam();
    void    removeDistant();
    void    updateRamps(float32 dt);
    boolean addRampVehicle(const traffic::Ramp& ramp, float32 s, float32 speed);

    // ─── Scenario direction ────────────────────────────────────────────
    void     stageEmergencyBrake();
    void     directEmergencyBrake(float32 dt);
    void     directSlowVehicle(float32 dt);
    void     recruitEscorts();
    void     releaseActors();
    Vehicle* find(uint32 id);

    RoadModel               road_;
    traffic::Route          route_;
    traffic::CrossTraffic   cross_traffic_;
    traffic::Pedestrians    pedestrians_;
    traffic::Rng            rng_;

    ScenarioConfig             cfg_;
    std::vector<Vehicle>       vehicles_;
    std::vector<traffic::Body> bodies_;          ///< [0] = ego, [i + 1] = vehicles_[i]
    traffic::Driver            ego_driver_;      ///< What others assume about the ego's driver

    uint32  run_id_        = 0;
    uint32  next_id_       = 1;
    float32 time_          = 0.0f;               ///< Seconds since the run started
    size_t  wanted_count_  = 0;                  ///< Main-road vehicles to maintain
    float32 next_spawn_    = 0.0f;               ///< [s]

    uint32  actor_id_      = 0;                  ///< Lead or slow vehicle of the current event
    float32 event_timer_   = 0.0f;               ///< Meaning depends on the scenario [s]
    float32 stand_time_    = 0.0f;               ///< [s]
};

} // namespace adas

#endif // ADAS_SWC_ENVIRONMENT_MODEL_SWC_HPP
