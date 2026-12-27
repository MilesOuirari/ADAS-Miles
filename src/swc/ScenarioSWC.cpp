#include "swc/ScenarioSWC.hpp"

#include <algorithm>

namespace adas {

ScenarioSWC::ScenarioSWC()
    : ComponentBase("ScenarioSWC") {}

bool ScenarioSWC::onInit() {
    buildScenarios();
    log_.info("Loaded " + std::to_string(scenarios_.size()) + " scenarios");
    return true;
}

bool ScenarioSWC::onConfigure() {
    if (run_id_ == 0) start(current_);
    return true;
}

void ScenarioSWC::onStep(float dt) {
    elapsed_ += dt;
    if (auto_cycle_ && elapsed_ > ends_at_) nextScenario();

    ScenarioConfig cfg = scenarios_[current_];
    cfg.run_id   = run_id_;
    cfg.seed     = seed_ + run_id_ - 1;   // every run differs, the whole session is reproducible
    cfg.elapsed  = elapsed_;
    cfg.duration = auto_cycle_ ? ends_at_ : 0.0f;
    port_scenario_config.write(cfg);
}

void ScenarioSWC::onShutdown() {}

// ─── Operator interface ────────────────────────────────────────────────────

void ScenarioSWC::start(int idx) {
    current_ = idx;
    elapsed_ = 0.0f;
    ends_at_ = scenarios_[current_].duration;
    ++run_id_;
    log_.info("Scenario " + std::to_string(idx + 1) + "/" + std::to_string(scenarioCount()) +
              ": " + scenarios_[current_].name);
}

void ScenarioSWC::nextScenario()    { start((current_ + 1) % scenarioCount()); }
void ScenarioSWC::prevScenario()    { start((current_ + scenarioCount() - 1) % scenarioCount()); }
void ScenarioSWC::restartScenario() { start(current_); }
void ScenarioSWC::setSeed(uint32 seed) { seed_ = seed; }

void ScenarioSWC::setScenario(int idx) {
    if (idx >= 0 && idx < scenarioCount()) start(idx);
}

void ScenarioSWC::setAutoCycle(boolean on) {
    constexpr float32 kNotice = 10.0f;   // [s] a scenario that was held for long does not vanish at once
    if (on && !auto_cycle_) ends_at_ = std::max(ends_at_, elapsed_ + kNotice);
    auto_cycle_ = on;
    log_.info(std::string("Auto-cycle ") + (on ? "on" : "off"));
}

// ─── Scenario definitions ──────────────────────────────────────────────────

void ScenarioSWC::buildScenarios() {
    const auto add = [this](ScenarioType type, const char* name, const char* description,
                            float32 initial_kph, float32 limit_kph, int density,
                            boolean intersections, float32 curves, float32 duration) {
        ScenarioConfig c;
        c.type             = type;
        c.name             = name;
        c.description      = description;
        c.initial_speed    = initial_kph;
        c.speed_limit      = limit_kph;
        c.traffic_density  = density;
        c.has_intersection = intersections;
        c.curve_intensity  = curves;
        c.duration         = duration;
        scenarios_.push_back(c);
    };

    scenarios_.clear();
    //                                                                                                          v0   limit dens  x-ing  curves  dur
    add(ScenarioType::HIGHWAY_CRUISE,      "Highway cruise",      "Light traffic, sweeping bends",              110.0f, 120.0f, 3, false, 0.06f, 40.0f);
    add(ScenarioType::CITY_DRIVING,        "City driving",        "Dense traffic between signalled junctions",   45.0f,  50.0f, 6, true,  0.12f, 50.0f);
    add(ScenarioType::EMERGENCY_BRAKE,     "Emergency brake",     "The car ahead brakes to a standstill",        80.0f,  80.0f, 3, false, 0.0f,  35.0f);
    add(ScenarioType::LANE_CHANGE,         "Lane change",         "A slow truck blocks the lane",               100.0f, 120.0f, 4, false, 0.05f, 40.0f);
    add(ScenarioType::TRAFFIC_JAM,         "Traffic jam",         "Stop-and-go congestion",                      15.0f,  50.0f, 10, false, 0.0f, 40.0f);
    add(ScenarioType::PEDESTRIAN_CROSSING, "Pedestrian crossing", "People step onto the zebra crossing",         40.0f,  50.0f, 3, false, 0.0f,  45.0f);
    add(ScenarioType::INTERSECTION,        "Intersection",        "Red light with crossing traffic",             50.0f,  50.0f, 4, true,  0.0f,  45.0f);
    add(ScenarioType::HIGHWAY_MERGE,       "Highway merge",       "Vehicles join from the on-ramp",             100.0f, 120.0f, 5, false, 0.05f, 40.0f);
}

} // namespace adas
