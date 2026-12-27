#include "swc/HudSWC.hpp"
#include <algorithm>
#include <cmath>

namespace adas {

using namespace planning;

namespace {

constexpr float32 kMinShowTime    = 0.6f;    ///< A message stays at least this long [s]
constexpr float32 kConfirmTime    = 0.3f;    ///< A new one must be wanted this long [s]
constexpr float32 kDetailPeriod   = 0.25f;   ///< Numbers and details change at most this often [s] ...
constexpr float32 kAlertPeriod    = 0.1f;    ///< ... and during an alert [s]
constexpr float32 kWarningDecel   = 3.2f;    ///< Required deceleration that calls for a warning [m/s²]
constexpr float32 kStandingSpeed  = 0.3f;    ///< [m/s]
constexpr float32 kMaxLeadGap     = 150.0f;  ///< [m]

std::string metres(float32 distance) {
    return std::to_string(std::max(0, static_cast<int>(std::lround(distance)))) + " m";
}

const char* nameOf(ObjectClass c) {
    switch (c) {
        case ObjectClass::CAR:        return "car";
        case ObjectClass::BUS:        return "bus";
        case ObjectClass::TRUCK:      return "truck";
        case ObjectClass::BIKE:       return "motorcycle";
        case ObjectClass::PEDESTRIAN: return "pedestrian";
    }
    return "vehicle";
}

boolean isUrgent(AdasState state) {
    return state == AdasState::AEB_ACTIVE || state == AdasState::AEB_WARNING || state == AdasState::SAFE_STOP;
}

} // namespace

HudSWC::HudSWC()
    : ComponentBase("HudSWC") {}

bool HudSWC::onInit() {
    shown_ = pending_ = {};
    return true;
}

bool HudSWC::onConfigure() {
    return port_scenario_config.isConnected() && port_ego_state.isConnected() &&
           port_object_list.isConnected() && port_road_features.isConnected() &&
           port_best_trajectory.isConnected();
}

void HudSWC::onShutdown() {}

void HudSWC::onStep(float dt) {
    const auto& cfg = port_scenario_config.read();
    const auto& ego = port_ego_state.read();
    const float32 v = ego.speed_kph / 3.6f;

    assess();
    const boolean new_lead = updateNumbers(cfg.run_id != run_id_, dt);

    const Message wanted = compose();
    if (cfg.run_id != run_id_) {
        run_id_      = cfg.run_id;
        shown_       = wanted;
        shown_time_  = pending_time_ = detail_time_ = 0.0f;
    } else {
        debounce(wanted, new_lead, dt);
    }

    HudState out;
    out.state         = shown_.state;
    out.headline      = shown_.headline;
    out.detail        = fillIn(shown_.detail);
    out.set_speed_kph = cfg.speed_limit;
    if (lead_.found) {
        const float32 closing = v - lead_.speed;
        out.lead_id        = lead_.id;
        out.lead_gap       = lead_.gap;
        out.lead_speed_kph = lead_.speed * 3.6f;
        out.time_gap       = v > 0.5f ? lead_.gap / v : 0.0f;
        out.ttc            = closing > 0.3f ? std::min(lead_.gap / closing, kNoTtc) : kNoTtc;
        out.gap_metres     = gap_metres_;
        out.gap_tenths     = gap_tenths_;
    }
    port_hud_state.write(out);
}

// ─── Situation ─────────────────────────────────────────────────────────────

void HudSWC::assess() {
    const auto& ego        = port_ego_state.read();
    const auto& objects    = port_object_list.read();
    const auto& trajectory = port_best_trajectory.read();
    const float32 v = ego.speed_kph / 3.6f;

    // The corridor is where the planner is going to drive, not where the bonnet points
    EgoPath path;
    path.fill(ego.lane_x);
    if (trajectory.valid && trajectory.point_count > 0) {
        for (size_t i = 0; i < path.size(); ++i) {
            path[i] = trajectory.points[std::min(i, trajectory.point_count - 1)].x;
        }
    }

    threat_ = {};
    Lead along, across;
    for (size_t i = 0; i < std::min(objects.count, kMaxObjects); ++i) {
        const Track   t   = makeTrack(objects.objects[i]);
        const float32 gap = t.rear() - (ego.world_y + kHalfEgoLength);
        // Far away only matters if we get there soon
        if (t.s < ego.world_y || gap > std::max(kMaxLeadGap, 12.0f * (v - t.v))) continue;

        const Threat threat = assessThreat(t, corridorMask(t, path, clearanceFor(t, true)), ego.world_y, v);
        if (threat.decel > threat_.decel) threat_ = threat;

        const TimeMask mask = corridorMask(t, path, clearanceFor(t, false));
        TimeWindow relevant = { 0.0f, 1.5f };
        if (t.crossing) {
            relevant = passingTime(t, ego.world_y, v, 1.5f);
            if (v < 3.0f) relevant = { 0.0f, 3.0f };
        }
        if ((mask & windowMask(relevant.from, relevant.to)) == 0) continue;
        Lead& nearest = t.crossing ? across : along;
        if (!nearest.found || gap < nearest.gap) {
            nearest = { true, t.id, t.class_id, std::max(gap, 0.0f), t.v, t.a };
        }
    }
    lead_ = across.found && brakingForCrossing() && (!along.found || across.gap < along.gap) ? across : along;
}

boolean HudSWC::brakingForCrossing() const {
    const auto& trajectory = port_best_trajectory.read();
    if (trajectory.maneuver == Maneuver::EMERGENCY_BRAKE || threat_.decel > kWarningDecel) return true;
    switch (reasonFromText(trajectory.description)) {
        case DriveReason::CROSSWALK:
        case DriveReason::PEDESTRIAN:
        case DriveReason::CROSSING_TRAFFIC: return true;
        default:                            return false;
    }
}

/// Rounds the distance and time to the lead for display. A small hysteresis
/// keeps the last digit from flickering.
boolean HudSWC::updateNumbers(boolean new_run, float32 dt) {
    if (!lead_.found) return false;
    const boolean new_lead = new_run || lead_.id != number_id_;
    number_id_    = lead_.id;
    number_time_ += dt;
    if (!new_lead && number_time_ < (isUrgent(shown_.state) ? kAlertPeriod : kDetailPeriod)) return false;

    const auto steady = [new_lead](int& shown, float32 value) {
        if (new_lead || std::abs(value - static_cast<float32>(shown)) > 0.6f) shown = static_cast<int>(std::lround(value));
    };
    const float32 v = port_ego_state.read().speed_kph / 3.6f;
    steady(gap_metres_, lead_.gap);
    steady(gap_tenths_, 10.0f * lead_.gap / std::max(v, 0.5f));
    number_time_ = 0.0f;
    return new_lead;
}

/// In Message::detail '#' stands for the distance to the lead and '@' for the time
/// gap. Filled in on publishing, the text and the numbers beside it always agree.
std::string HudSWC::fillIn(const std::string& detail) const {
    std::string text;
    for (const char c : detail) {
        if      (c == '#') text += metres(static_cast<float32>(gap_metres_));
        else if (c == '@') text += std::to_string(gap_tenths_ / 10) + "." + std::to_string(gap_tenths_ % 10) + " s";
        else                     text += c;
    }
    return text;
}

float32 HudSWC::distanceToStopLine() const {
    const auto& features = port_road_features.read();
    const float32 front  = port_ego_state.read().world_y + kHalfEgoLength;
    float32 nearest = 1.0e6f;
    for (size_t i = 0; i < features.intersection_count; ++i) {
        const float32 dist = features.intersections[i].stop_line_s - front;
        if (dist > -3.0f) nearest = std::min(nearest, std::max(dist, 0.0f));
    }
    return nearest;
}

float32 HudSWC::distanceToCrossing() const {
    const auto& features = port_road_features.read();
    const float32 front  = port_ego_state.read().world_y + kHalfEgoLength;
    float32 nearest = 1.0e6f;
    for (size_t i = 0; i < features.crosswalk_count; ++i) {
        const float32 dist = features.crosswalks[i].s - 2.0f - front;
        if (features.crosswalks[i].occupied && dist > -1.0f) nearest = std::min(nearest, std::max(dist, 0.0f));
    }
    return nearest;
}

// ─── Wording ───────────────────────────────────────────────────────────────

HudSWC::Message HudSWC::compose() const {
    const auto& ego        = port_ego_state.read();
    const auto& trajectory = port_best_trajectory.read();

    if (ego.safe_stop) {
        return { AdasState::SAFE_STOP, "Safe stop", "Control signal lost, braking" };
    }
    if (!ego.autopilot_engaged) {
        return { AdasState::INACTIVE, "Autopilot off", "" };
    }

    const boolean pedestrian = lead_.found && lead_.class_id == ObjectClass::PEDESTRIAN;
    if (trajectory.maneuver == Maneuver::EMERGENCY_BRAKE) {
        return { AdasState::AEB_ACTIVE, "Emergency braking",
                 pedestrian                                        ? "Pedestrian ahead"
                 : lead_.found && lead_.speed < kStandingSpeed     ? "Vehicle ahead has stopped"
                 : lead_.found && lead_.accel < -1.5f              ? "Vehicle ahead is stopping"
                                                                   : "Obstacle ahead" };
    }
    if (threat_.decel > kWarningDecel) {
        return { AdasState::AEB_WARNING, "Collision warning",
                 pedestrian ? "Pedestrian # ahead" : lead_.found ? "Vehicle # ahead" : "Vehicle ahead" };
    }
    if (trajectory.maneuver == Maneuver::LANE_CHANGE_LEFT) {
        return { AdasState::LANE_CHANGE_LEFT, "Changing lane left", trajectory.description };
    }
    if (trajectory.maneuver == Maneuver::LANE_CHANGE_RIGHT) {
        return { AdasState::LANE_CHANGE_RIGHT,
                 reasonFromText(trajectory.description) == DriveReason::KEEP_RIGHT ? "Moving back right"
                                                                                   : "Changing lane right",
                 reasonFromText(trajectory.description) == DriveReason::KEEP_RIGHT ? "Right lane is free"
                                                                                   : trajectory.description };
    }

    const DriveReason reason = reasonFromText(trajectory.description);
    switch (reason) {
        case DriveReason::RED_LIGHT:
        case DriveReason::YELLOW_LIGHT:
        case DriveReason::CROSSWALK:
        case DriveReason::PEDESTRIAN:
        case DriveReason::CROSSING_TRAFFIC:
        case DriveReason::JUNCTION_BLOCKED:
            return composeStop(reason);
        case DriveReason::FOLLOW:
            return composeFollow();
        case DriveReason::CUT_IN:
            return { AdasState::FOLLOWING, "Making room", "Vehicle cutting in ahead" };
        case DriveReason::MERGING_TRAFFIC:
            return { AdasState::FOLLOWING, "Making room", "Vehicle merging from the right" };
        case DriveReason::NO_OBJECT_DATA:
            return { AdasState::STOPPING, "Stopping", "No object data" };
        case DriveReason::BEND:
            return { AdasState::CRUISE, "Slowing for bend", "Bend ahead" };
        case DriveReason::CHANGE_ABORTED:
            return { AdasState::CRUISE, "Lane change cancelled", "Gap is no longer safe" };
        default:
            break;
    }
    // At about our own speed a vehicle ahead does not restrict us, but we are behind it all the same
    const float32 v = ego.speed_kph / 3.6f;
    if (lead_.found && !pedestrian && lead_.gap < std::max(10.0f, 2.5f * v)) return composeFollow();
    return { AdasState::CRUISE, "Cruising",
             lead_.found ? "Next vehicle # ahead" : "Road is clear" };
}

HudSWC::Message HudSWC::composeStop(DriveReason reason) const {
    const boolean standing = port_ego_state.read().speed_kph / 3.6f < kStandingSpeed;
    Message m;
    m.state = AdasState::STOPPING;
    switch (reason) {
        case DriveReason::RED_LIGHT:
        case DriveReason::YELLOW_LIGHT:
            m.headline = reason == DriveReason::RED_LIGHT ? (standing ? "Waiting at red light"     : "Stopping for red light")
                                                          : (standing ? "Waiting at traffic light" : "Stopping for yellow light");
            m.detail   = standing ? "Continues on green" : metres(distanceToStopLine()) + " to stop line";
            break;
        case DriveReason::JUNCTION_BLOCKED:
            m.headline = "Keeping junction clear";
            m.detail   = "Traffic is backed up ahead";
            break;
        case DriveReason::CROSSING_TRAFFIC:
            m.headline = "Yielding to traffic";
            m.detail   = lead_.found ? "Crossing " + std::string(nameOf(lead_.class_id)) + " ahead"
                                     : "Crossing vehicle ahead";
            break;
        case DriveReason::CROSSWALK:
            m.headline = "Yielding to pedestrians";
            m.detail   = standing ? "Waiting until the crossing is clear"
                                  : metres(distanceToCrossing()) + " to crossing";
            break;
        default:
            m.headline = "Yielding to pedestrian";
            m.detail   = lead_.found ? "Pedestrian # ahead" : "Pedestrian on the road";
            break;
    }
    return m;
}

HudSWC::Message HudSWC::composeFollow() const {
    const auto&   trajectory  = port_best_trajectory.read();
    const float32 v           = port_ego_state.read().speed_kph / 3.6f;
    const boolean pulling_off = port_ego_state.read().accel > 0.2f;
    if (!lead_.found) return { AdasState::FOLLOWING, "Following", "Vehicle far ahead" };

    if (v < kStandingSpeed && lead_.speed < 1.0f && !pulling_off) {
        return { AdasState::STOPPING, "Waiting in traffic", std::string("# to ") + nameOf(lead_.class_id) + " ahead" };
    }
    if (lead_.speed < 1.0f && !pulling_off && trajectory.target_speed < 0.6f * v) {
        return { AdasState::STOPPING, "Stopping in traffic", std::string("# to ") + nameOf(lead_.class_id) + " ahead" };
    }
    return { AdasState::FOLLOWING, "Following",
             v > 3.0f ? std::string("# · @ behind ") + nameOf(lead_.class_id) : "# to vehicle ahead" };
}

/// Keeps the display calm. Warnings are exempt when they appear, not when they go.
void HudSWC::debounce(const Message& wanted, boolean new_lead, float32 dt) {
    shown_time_  += dt;
    detail_time_ += dt;

    const boolean same = wanted.state == shown_.state && wanted.headline == shown_.headline;
    if (same) {
        pending_time_ = 0.0f;
        if ((new_lead || detail_time_ >= kDetailPeriod) && wanted.detail != shown_.detail) {
            shown_.detail = wanted.detail;
            detail_time_  = 0.0f;
        }
        return;
    }

    if (wanted.state != pending_.state || wanted.headline != pending_.headline) pending_time_ = 0.0f;
    pending_       = wanted;
    pending_time_ += dt;

    const boolean at_once = isUrgent(wanted.state) && !(shown_.state == AdasState::SAFE_STOP) &&
                            !(shown_.state == AdasState::AEB_ACTIVE && wanted.state == AdasState::AEB_WARNING);
    if (at_once || (pending_time_ >= kConfirmTime && shown_time_ >= kMinShowTime)) {
        shown_        = wanted;
        shown_time_   = 0.0f;
        pending_time_ = 0.0f;
        detail_time_  = 0.0f;
    }
}

} // namespace adas
