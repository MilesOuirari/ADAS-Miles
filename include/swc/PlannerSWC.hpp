#ifndef ADAS_SWC_PLANNER_SWC_HPP
#define ADAS_SWC_PLANNER_SWC_HPP

/**
 * @file PlannerSWC.hpp
 * @brief The driving brain: predicts traffic, picks a lane, controls speed and
 *        steering, and brakes in an emergency.
 *
 * Every cycle runs the same chain:
 *
 *   perceive   objects → tracks with a prediction, road → speed envelope
 *   stops      lights, crossings and crossing traffic → points we must not pass
 *   strategy   cost per lane → start / cancel / abort / finish a lane change
 *   demand     minimum over all longitudinal constraints (comfort law)
 *   AEB        independent collision check, overrides the comfort law
 *   publish    trajectory (the same laws, simulated 4 s ahead) and E2E command
 */

#include "core/ComponentBase.hpp"
#include "core/Port.hpp"
#include "data/DataModels.hpp"
#include "planning/DriveReason.hpp"
#include "planning/LateralProfile.hpp"
#include "planning/SpeedEnvelope.hpp"
#include "planning/Threat.hpp"
#include "planning/Track.hpp"
#include "safety/E2EProtection.hpp"
#include "world/RoadMath.hpp"
#include <array>
#include <string>
#include <tuple>

namespace adas {

class PlannerSWC : public ComponentBase {
public:
    PlannerSWC();

    // ─── Ports ─────────────────────────────────────────────────────────
    SenderPort<Trajectory>                 port_best_trajectory;
    SenderPort<std::string>                port_decision_text;
    SenderPort<SafePacket<ControlCommand>> port_control_command;   ///< E2E protected
    ReceiverPort<ScenarioConfig>           port_scenario_config;
    ReceiverPort<EgoState>                 port_ego_state;
    ReceiverPort<ObjectList>               port_object_list;
    ReceiverPort<RoadGeometry>             port_road_geometry;
    ReceiverPort<RoadFeatures>             port_road_features;

protected:
    bool onInit() override;
    bool onConfigure() override;
    void onStep(float dt) override;
    void onShutdown() override;

private:
    // ─── What the planner sees this cycle ──────────────────────────────
    struct Ego {
        float32 s = 0.0f, d = 0.0f, v = 0.0f, v_lat = 0.0f, a_lat = 0.0f;
        boolean safe_stop = false;
    };

    /// A point the front bumper must not pass.
    struct StopPoint {
        float32               s         = 0.0f;
        float32               max_decel = planning::kMaxFollowDecel;
        planning::DriveReason reason    = planning::DriveReason::CLEAR_ROAD;
    };

    /// A lateral path over the grid horizon and where each track gets in its way.
    struct PathPlan {
        planning::EgoPath                           path{};
        std::array<planning::TimeMask, kMaxObjects> masks{};
        std::array<planning::TimeMask, kMaxObjects> tight{};
    };

    struct Demand {
        float32               accel      = 0.0f;
        planning::DriveReason reason     = planning::DriveReason::CLEAR_ROAD;
        float32               gap        = 0.0f;   ///< To whatever dictates the demand [m]
        float32               lead_speed = 0.0f;   ///< Of the vehicle that dictates it [m/s]
    };

    /// Simulated ego motion on the grid.
    struct Rollout {
        std::array<float32, planning::kGridSize> s{};
        std::array<float32, planning::kGridSize> v{};
        float32 min_accel = 0.0f;
        float32 min_speed = 0.0f;
    };

    // ─── What it remembers ─────────────────────────────────────────────
    enum class LateralPhase : uint8 { KEEP, SIGNAL, MOVE, RETURN };

    struct LaneState {
        LateralPhase             phase      = LateralPhase::KEEP;
        int                      lane       = kEgoDefaultLane;   ///< Lane we are in, or leaving
        int                      target     = kEgoDefaultLane;   ///< Lane we are going to
        planning::LateralProfile profile{ laneCenter(kEgoDefaultLane) };
        float32                  clock      = 0.0f;              ///< Time along the profile
        float32                  signalling = 0.0f;              ///< Indicator on for [s]
        planning::DriveReason    reason     = planning::DriveReason::KEEP_RIGHT;
        float32                  cooldown_left  = 1.0f;          ///< Before the next change to the left [s]
        float32                  cooldown_right = 1.0f;
        int                      wish       = 0;                 ///< -1 left, +1 right: persistent benefit
        float32                  wish_time  = 0.0f;
    };

    struct LaneCosts {
        std::array<float32, kNumLanes> near_loss{};   ///< Mean speed lost over 10 s [m/s]
        std::array<float32, kNumLanes> far_loss{};    ///< The same over 16 s
        std::array<float32, kNumLanes> cost{};
    };

    struct AebState {
        boolean active     = false;
        uint32  object_id  = 0;
        float32 clear_time = 0.0f;   ///< How long the threat has been gone [s]
        float32 on_time    = 0.0f;
        float32 stay_put   = 0.0f;   ///< After an emergency stop: do not roll up to the obstacle [s]
    };

    /// Stop or drive through on yellow? Decided once per yellow phase.
    struct LightDecision {
        float32 stop_line_s = 0.0f;
        boolean made        = false;
        boolean go          = false;
    };

    struct WorldState {
        LaneState lane;
        LaneCosts costs;
        AebState  aeb;
        float32   accel          = 0.0f;     ///< Last longitudinal request
        boolean   holding        = false;    ///< Standing on the brake
        boolean   has_history    = false;
        float32   previous_v_lat = 0.0f;
        float32   strategy_timer = 0.0f;
        std::array<LightDecision, std::tuple_size_v<decltype(RoadFeatures::intersections)>> lights{};
    };

    // ─── Chain ─────────────────────────────────────────────────────────
    void perceive(float32 dt);
    void collectStops();
    void addLightStops(const RoadFeatures& features);
    void addCrosswalkStops(const RoadFeatures& features);
    void addCrossingStops();
    void addStop(float32 s, planning::DriveReason reason);
    boolean decideToClear(const Intersection& light, float32 dist, float32 needed);

    void   updateStrategy(float32 dt);
    void   evaluateLanes();
    void   considerLaneChange(float32 dt);
    void   superviseLaneChange();
    void   returnToLane();
    float32 laneLoss(int lane, float32& far_loss) const;
    boolean nearRamp(float32 seconds, boolean& traffic) const;
    boolean nearConflictZone(float32 seconds) const;
    boolean changeIsSafe(int target, const PathPlan& plan, float32 until, boolean started) const;

    Demand  longitudinalDemand(const PathPlan& plan, int step, float32 s, float32 v) const;
    Rollout simulate(const PathPlan& plan) const;
    float32 emergencyBrake(float32 dt);
    float32 holdAtStandstill(const Demand& demand);

    planning::EgoPath pathAlong(const planning::LateralProfile& profile, float32 clock, float32 delay) const;
    void    planAlong(PathPlan& plan) const;   ///< Fills the masks for plan.path
    float32 clockRate(const planning::LateralState& ref) const;
    float32 steer(float32 dt);

    Maneuver   maneuver() const;
    Trajectory buildTrajectory(const Demand& demand, const Rollout& rollout) const;
    std::string describe(const Demand& demand, const Trajectory& trajectory) const;

    // ─── State ─────────────────────────────────────────────────────────
    E2EProtector e2e_;
    uint32       run_id_ = 0;
    WorldState   world_;

    // Rebuilt every cycle, members only to avoid re-allocating large buffers
    Ego                                       ego_;
    std::array<planning::Track, kMaxObjects>  tracks_{};
    size_t                                    track_count_ = 0;
    std::array<StopPoint, 16>                 stops_{};
    size_t                                    stop_count_  = 0;
    planning::SpeedEnvelope                   envelope_;
    PathPlan                                  plan_;
};

} // namespace adas

#endif // ADAS_SWC_PLANNER_SWC_HPP
