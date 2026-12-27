#ifndef ADAS_SWC_HUD_SWC_HPP
#define ADAS_SWC_HUD_SWC_HPP

#include "core/ComponentBase.hpp"
#include "core/Port.hpp"
#include "data/DataModels.hpp"
#include "planning/DriveReason.hpp"
#include "planning/Threat.hpp"
#include "planning/Track.hpp"
#include <string>

namespace adas {

/**
 * @brief Decides WHAT the driver is told (state, lead vehicle, TTC, wording).
 *
 * Drawing it is the HudRenderer's job; this component has no OpenGL in it.
 */
class HudSWC : public ComponentBase {
public:
    HudSWC();

    // ─── Ports ─────────────────────────────────────────────────────────
    SenderPort<HudState>         port_hud_state;
    ReceiverPort<ScenarioConfig> port_scenario_config;
    ReceiverPort<EgoState>       port_ego_state;
    ReceiverPort<ObjectList>     port_object_list;
    ReceiverPort<RoadFeatures>   port_road_features;
    ReceiverPort<Trajectory>     port_best_trajectory;

protected:
    bool onInit() override;
    bool onConfigure() override;
    void onStep(float dt) override;
    void onShutdown() override;

private:
    /// What the display says, as opposed to the numbers next to it.
    struct Message {
        AdasState   state = AdasState::INACTIVE;
        std::string headline;
        std::string detail;         ///< With placeholders for the distance and time to the lead, see fillIn()
    };

    /// The object that matters most in our corridor. Whatever crosses the road
    /// only counts while we brake for it, otherwise it hides the vehicle we follow.
    struct Lead {
        boolean     found    = false;
        uint32      id       = 0;
        ObjectClass class_id = ObjectClass::CAR;
        float32     gap      = 0.0f;
        float32     speed    = 0.0f;
        float32     accel    = 0.0f;
    };

    void    assess();   ///< Fills lead_ and threat_
    boolean brakingForCrossing() const;
    boolean updateNumbers(boolean new_run, float32 dt);   ///< True if there is another lead than before
    std::string fillIn(const std::string& detail) const;
    Message compose() const;
    Message composeStop(planning::DriveReason reason) const;
    Message composeFollow() const;
    float32 distanceToStopLine() const;
    float32 distanceToCrossing() const;
    void    debounce(const Message& wanted, boolean new_lead, float32 dt);

    Lead             lead_;
    planning::Threat threat_;

    Message shown_;
    Message pending_;
    float32 shown_time_   = 0.0f;   ///< Since the shown state/headline appeared [s]
    float32 pending_time_ = 0.0f;   ///< Since a different one is wanted [s]
    float32 detail_time_  = 0.0f;   ///< Since the detail line was refreshed [s]

    uint32  number_id_    = 0;      ///< Lead the displayed numbers belong to
    int     gap_metres_   = 0;
    int     gap_tenths_   = 0;
    float32 number_time_  = 0.0f;   ///< Since the numbers were refreshed [s]

    uint32  run_id_       = 0;
};

} // namespace adas

#endif // ADAS_SWC_HUD_SWC_HPP
