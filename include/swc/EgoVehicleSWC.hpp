#ifndef ADAS_SWC_EGO_VEHICLE_SWC_HPP
#define ADAS_SWC_EGO_VEHICLE_SWC_HPP

/**
 * @file EgoVehicleSWC.hpp
 * @brief The ego vehicle: actuators, dynamics and the receiving end of the
 *        E2E-protected control path.
 *
 * Commands that fail the CRC/counter check are never executed. If no valid
 * command arrives for kMaxMissedCommands cycles the vehicle brakes to a
 * standstill without steering any further (safe stop). Until it stands, all it
 * accepts from the planner is a request to brake harder.
 */

#include "core/ComponentBase.hpp"
#include "core/Port.hpp"
#include "data/DataModels.hpp"
#include "safety/E2EProtection.hpp"

namespace adas {

class EgoVehicleSWC : public ComponentBase {
public:
    EgoVehicleSWC();

    // ─── Ports ─────────────────────────────────────────────────────────
    SenderPort<EgoState>                     port_ego_state;
    ReceiverPort<ScenarioConfig>             port_scenario_config;
    ReceiverPort<SafePacket<ControlCommand>> port_control_command;

    // ─── Vehicle limits ────────────────────────────────────────────────
    static constexpr float32 kMaxAccel          = 3.0f;    ///< [m/s²]
    static constexpr float32 kMaxDecel          = 9.0f;    ///< Dry road, full braking [m/s²]
    static constexpr float32 kMaxLateralAccel   = 4.0f;    ///< [m/s²]
    static constexpr float32 kAccelLag          = 0.12f;   ///< Actuator time constant [s]
    static constexpr float32 kLateralLag        = 0.10f;   ///< [s]
    static constexpr int     kMaxMissedCommands = 6;       ///< ~100 ms at 60 Hz
    static constexpr float32 kSafeStopDecel     = 3.5f;    ///< [m/s²]

protected:
    bool onInit() override;
    bool onConfigure() override;
    void onStep(float dt) override;
    void onShutdown() override;

private:
    void resetTo(const ScenarioConfig& cfg);
    void receiveCommand();
    void integrate(float32 dt);

    E2EChecker     e2e_;
    ControlCommand command_;
    int            missed_commands_ = 0;
    boolean        safe_stop_       = false;   ///< Once begun it lasts until the vehicle stands
    uint32         run_id_          = 0;

    float32 s_     = 0.0f;
    float32 d_     = 0.0f;
    float32 v_     = 0.0f;   ///< [m/s]
    float32 a_     = 0.0f;
    float32 v_lat_ = 0.0f;
    float32 a_lat_ = 0.0f;
};

} // namespace adas

#endif // ADAS_SWC_EGO_VEHICLE_SWC_HPP
