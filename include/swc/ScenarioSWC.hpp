#ifndef ADAS_SWC_SCENARIO_SWC_HPP
#define ADAS_SWC_SCENARIO_SWC_HPP

/**
 * @file ScenarioSWC.hpp
 * @brief Selects the active driving scenario and publishes its configuration.
 *
 * Every (re)start increments ScenarioConfig::run_id; all other components
 * watch that number and rebuild their world state when it changes.
 */

#include "core/ComponentBase.hpp"
#include "core/Port.hpp"
#include "data/DataModels.hpp"
#include <vector>

namespace adas {

class ScenarioSWC : public ComponentBase {
public:
    ScenarioSWC();

    // ─── Ports ─────────────────────────────────────────────────────────
    SenderPort<ScenarioConfig> port_scenario_config;

    // ─── Operator interface (keyboard, command line, tests) ────────────
    void nextScenario();
    void prevScenario();
    void setScenario(int idx);          ///< Out-of-range indices are ignored
    void restartScenario();
    void setAutoCycle(boolean on);      ///< Switched on late in a scenario, it leaves a few more seconds to watch
    void setSeed(uint32 seed);          ///< Takes effect with the next scenario (re)start

    boolean autoCycle() const { return auto_cycle_; }
    int     currentIndex() const { return current_; }
    int     scenarioCount() const { return static_cast<int>(scenarios_.size()); }

protected:
    bool onInit() override;
    bool onConfigure() override;
    void onStep(float dt) override;
    void onShutdown() override;

private:
    void start(int idx);
    void buildScenarios();

    std::vector<ScenarioConfig> scenarios_;
    int     current_    = 0;
    boolean auto_cycle_ = true;
    uint32  run_id_     = 0;
    uint32  seed_       = 1;
    float32 elapsed_    = 0.0f;
    float32 ends_at_    = 0.0f;         ///< Value of elapsed_ at which auto-cycle moves on
};

} // namespace adas

#endif // ADAS_SWC_SCENARIO_SWC_HPP
