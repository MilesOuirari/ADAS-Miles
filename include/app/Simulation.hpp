#ifndef ADAS_APP_SIMULATION_HPP
#define ADAS_APP_SIMULATION_HPP

/**
 * @file Simulation.hpp
 * @brief Owns the simulation components, wires them on the bus and steps them.
 *
 * Contains no window and no OpenGL, so the tests drive exactly the same
 * system the application shows.
 */

#include "core/IComponent.hpp"
#include "core/Logger.hpp"
#include "core/SignalBus.hpp"
#include "data/DataModels.hpp"
#include "swc/EgoVehicleSWC.hpp"
#include "swc/EnvironmentModelSWC.hpp"
#include "swc/HudSWC.hpp"
#include "swc/PlannerSWC.hpp"
#include "swc/ScenarioSWC.hpp"

#include <array>

namespace adas {

class Simulation {
public:
    static constexpr float32 kStep = 1.0f / 60.0f;   ///< Fixed cycle time [s]

    Simulation();
    ~Simulation();
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;

    bool init();       ///< Initialise, wire and configure every component
    void step();       ///< One cycle of kStep seconds
    void shutdown();   ///< Idempotent

    ScenarioSWC& scenario() { return scenario_; }
    SignalBus&   bus()      { return bus_; }

private:
    bool wire();

    SignalBus bus_;

    ScenarioSWC         scenario_;
    EgoVehicleSWC       ego_;
    EnvironmentModelSWC environment_;
    PlannerSWC          planner_;
    HudSWC              hud_;

    /// Execution order. The ego integrates the command planned in the previous
    /// cycle; everyone after it sees the vehicle where it is now.
    std::array<IComponent*, 5> components_{ &scenario_, &ego_, &environment_, &planner_, &hud_ };

    Logger log_{"Simulation"};
};

} // namespace adas

#endif // ADAS_APP_SIMULATION_HPP
