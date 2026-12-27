#include "swc/EgoVehicleSWC.hpp"
#include "world/RoadMath.hpp"

namespace adas {

EgoVehicleSWC::EgoVehicleSWC()
    : ComponentBase("EgoVehicleSWC") {}

bool EgoVehicleSWC::onInit() {
    e2e_.reset();
    return true;
}

bool EgoVehicleSWC::onConfigure() {
    return port_scenario_config.isConnected() && port_control_command.isConnected();
}

void EgoVehicleSWC::onStep(float dt) {
    const auto& cfg = port_scenario_config.read();

    if (cfg.run_id != run_id_) {
        resetTo(cfg);
    } else {
        receiveCommand();
        integrate(dt);
    }

    EgoState ego;
    ego.speed_kph         = v_ * 3.6f;
    ego.speed_limit       = cfg.speed_limit;
    ego.autopilot_engaged = !safe_stop_;
    ego.scenario_index    = static_cast<int>(cfg.type);
    ego.world_y           = s_;
    ego.lane_x            = d_;
    ego.accel             = a_;
    ego.lateral_speed     = v_lat_;
    ego.yaw               = std::atan2(v_lat_, std::max(v_, 1.0f));
    ego.braking           = a_ < -0.7f || (v_ < 0.3f && (safe_stop_ || command_.accel <= 0.0f));
    ego.safe_stop         = safe_stop_;
    if (!safe_stop_) {
        ego.indicator = command_.maneuver == Maneuver::LANE_CHANGE_LEFT  ? -1
                      : command_.maneuver == Maneuver::LANE_CHANGE_RIGHT ?  1 : 0;
    }
    port_ego_state.write(ego);
}

void EgoVehicleSWC::onShutdown() {}

/// A new scenario run is a new world: put the vehicle at its start line.
void EgoVehicleSWC::resetTo(const ScenarioConfig& cfg) {
    run_id_ = cfg.run_id;
    s_      = 0.0f;
    d_      = laneCenter(kEgoDefaultLane);
    v_      = cfg.initial_speed / 3.6f;
    a_ = v_lat_ = a_lat_ = 0.0f;

    // Whatever is still in the slot was planned for the previous world. Dropping
    // it skips a counter value, so the checker has to resynchronise as well.
    command_ = {};
    missed_commands_ = 0;
    safe_stop_       = false;
    port_control_command.clearUpdated();
    e2e_.reset();
}

void EgoVehicleSWC::receiveCommand() {
    if (port_control_command.isUpdated()) {
        port_control_command.clearUpdated();
        const auto& packet = port_control_command.read();
        if (e2e_.check(packet)) {
            command_ = packet.payload;
            missed_commands_ = 0;
            if (v_ < 0.1f) safe_stop_ = false;
            return;
        }
        log_.warn("Control command rejected by E2E check");
    }

    if (++missed_commands_ > kMaxMissedCommands && !safe_stop_) {
        safe_stop_ = true;
        log_.error("No valid control command — safe stop");
    }
}

void EgoVehicleSWC::integrate(float32 dt) {
    float32 a_req     = command_.accel;
    float32 a_lat_req = command_.lateral_accel;

    if (safe_stop_) {
        a_req     = std::min(a_req, -kSafeStopDecel);   // never softer than what was last asked for
        a_lat_req = -2.0f * v_lat_;     // stop drifting, stay where we are
    }

    a_req     = std::clamp(a_req, -kMaxDecel, kMaxAccel);
    a_lat_req = std::clamp(a_lat_req, -kMaxLateralAccel, kMaxLateralAccel);

    // First-order actuator lag
    a_     += (a_req - a_) * std::min(1.0f, dt / kAccelLag);
    a_lat_ += (a_lat_req - a_lat_) * std::min(1.0f, dt / kLateralLag);

    const float32 v_before = v_;
    v_ = std::max(0.0f, v_ + a_ * dt);
    if (v_ == 0.0f && a_ < 0.0f) a_ = 0.0f;
    s_ += 0.5f * (v_before + v_) * dt;

    // Wheels only roll forward: lateral speed is bounded by the steering angle.
    const float32 v_lat_max = 0.25f * v_;
    v_lat_ = std::clamp(v_lat_ + a_lat_ * dt, -v_lat_max, v_lat_max);
    d_    += v_lat_ * dt;
}

} // namespace adas
