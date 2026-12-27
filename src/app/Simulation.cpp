#include "app/Simulation.hpp"

namespace adas {

Simulation::Simulation() = default;

Simulation::~Simulation() { shutdown(); }

bool Simulation::init() {
    for (auto* c : components_) {
        if (!c->init()) return false;
    }
    if (!wire()) return false;
    for (auto* c : components_) {
        if (!c->configure()) return false;
    }
    return true;
}

void Simulation::step() {
    for (auto* c : components_) c->step(kStep);
}

void Simulation::shutdown() {
    for (auto it = components_.rbegin(); it != components_.rend(); ++it) {
        if ((*it)->state() != ComponentState::SHUTDOWN) (*it)->shutdown();
    }
}

bool Simulation::wire() {
    bus_.registerSender(signal::SCENARIO_CONFIG,  scenario_.port_scenario_config);
    bus_.registerSender(signal::EGO_STATE,        ego_.port_ego_state);
    bus_.registerSender(signal::ROAD_GEOMETRY,    environment_.port_road_geometry);
    bus_.registerSender(signal::ROAD_FEATURES,    environment_.port_road_features);
    bus_.registerSender(signal::OBJECT_LIST,      environment_.port_object_list);
    bus_.registerSender(signal::BEST_TRAJECTORY,  planner_.port_best_trajectory);
    bus_.registerSender(signal::PLANNER_DECISION, planner_.port_decision_text);
    bus_.registerSender(signal::CONTROL_COMMAND,  planner_.port_control_command);
    bus_.registerSender(signal::HUD_STATE,        hud_.port_hud_state);

    bool ok = true;
    ok &= bus_.connectReceiver(signal::SCENARIO_CONFIG, ego_.port_scenario_config);
    ok &= bus_.connectReceiver(signal::CONTROL_COMMAND, ego_.port_control_command);

    ok &= bus_.connectReceiver(signal::SCENARIO_CONFIG, environment_.port_scenario_config);
    ok &= bus_.connectReceiver(signal::EGO_STATE,       environment_.port_ego_state);

    ok &= bus_.connectReceiver(signal::SCENARIO_CONFIG, planner_.port_scenario_config);
    ok &= bus_.connectReceiver(signal::EGO_STATE,       planner_.port_ego_state);
    ok &= bus_.connectReceiver(signal::OBJECT_LIST,     planner_.port_object_list);
    ok &= bus_.connectReceiver(signal::ROAD_GEOMETRY,   planner_.port_road_geometry);
    ok &= bus_.connectReceiver(signal::ROAD_FEATURES,   planner_.port_road_features);

    ok &= bus_.connectReceiver(signal::SCENARIO_CONFIG, hud_.port_scenario_config);
    ok &= bus_.connectReceiver(signal::EGO_STATE,       hud_.port_ego_state);
    ok &= bus_.connectReceiver(signal::OBJECT_LIST,     hud_.port_object_list);
    ok &= bus_.connectReceiver(signal::ROAD_FEATURES,   hud_.port_road_features);
    ok &= bus_.connectReceiver(signal::BEST_TRAJECTORY, hud_.port_best_trajectory);

    if (!ok) log_.fatal("Signal wiring incomplete");
    return ok;
}

} // namespace adas
