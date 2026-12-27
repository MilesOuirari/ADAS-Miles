#ifndef ADAS_PLANNING_DRIVE_REASON_HPP
#define ADAS_PLANNING_DRIVE_REASON_HPP

/**
 * @file DriveReason.hpp
 * @brief Why the vehicle currently drives the way it does.
 *
 * The planner publishes the reason as Trajectory::description. The HUD maps the
 * text back to the enum, so both sides share one vocabulary without an extra signal.
 */

#include "data/DataModels.hpp"
#include <string>

namespace adas::planning {

enum class DriveReason : uint8 {
    CLEAR_ROAD,
    BEND,
    FOLLOW,
    CUT_IN,
    RED_LIGHT,
    YELLOW_LIGHT,
    CROSSWALK,
    PEDESTRIAN,
    CROSSING_TRAFFIC,
    JUNCTION_BLOCKED,
    MERGING_TRAFFIC,
    OVERTAKE,
    KEEP_RIGHT,
    MAKE_ROOM,
    CHANGE_ABORTED,
    EMERGENCY,
    NO_OBJECT_DATA,
    SAFE_STOP,
    COUNT
};

constexpr const char* reasonText(DriveReason reason) {
    switch (reason) {
        case DriveReason::CLEAR_ROAD:       return "Road is clear";
        case DriveReason::BEND:             return "Slowing for bend";
        case DriveReason::FOLLOW:           return "Following vehicle ahead";
        case DriveReason::CUT_IN:           return "Vehicle cutting in";
        case DriveReason::RED_LIGHT:        return "Stopping for red light";
        case DriveReason::YELLOW_LIGHT:     return "Stopping for yellow light";
        case DriveReason::CROSSWALK:        return "Yielding to pedestrians";
        case DriveReason::PEDESTRIAN:       return "Pedestrian on the road";
        case DriveReason::CROSSING_TRAFFIC: return "Waiting for crossing traffic";
        case DriveReason::JUNCTION_BLOCKED: return "Keeping junction clear";
        case DriveReason::MERGING_TRAFFIC:  return "Letting vehicle merge";
        case DriveReason::OVERTAKE:         return "Overtaking slower vehicle";
        case DriveReason::KEEP_RIGHT:       return "Moving back right";
        case DriveReason::MAKE_ROOM:        return "Making room for merging traffic";
        case DriveReason::CHANGE_ABORTED:   return "Lane change aborted";
        case DriveReason::EMERGENCY:        return "Emergency braking";
        case DriveReason::NO_OBJECT_DATA:   return "No object data";
        case DriveReason::SAFE_STOP:        return "Safe stop";
        case DriveReason::COUNT:            break;
    }
    return "";
}

/// Inverse of reasonText. Unknown text means nothing special is going on.
inline DriveReason reasonFromText(const std::string& text) {
    for (uint8 i = 0; i < static_cast<uint8>(DriveReason::COUNT); ++i) {
        const auto reason = static_cast<DriveReason>(i);
        if (text == reasonText(reason)) return reason;
    }
    return DriveReason::CLEAR_ROAD;
}

} // namespace adas::planning

#endif // ADAS_PLANNING_DRIVE_REASON_HPP
