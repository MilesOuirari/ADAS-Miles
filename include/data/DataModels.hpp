#ifndef ADAS_DATA_MODELS_HPP
#define ADAS_DATA_MODELS_HPP

/**
 * @file DataModels.hpp
 * @brief Every signal that crosses the SignalBus, with its bus ID.
 *
 * Units are SI (metres, seconds, m/s, radians) unless a field name says
 * otherwise (`_kph`).
 *
 * ## Road coordinates
 *
 * All longitudinal/lateral values are in road-aligned (Frenet) coordinates:
 *
 *   s  distance along the road centreline, increasing in driving direction
 *   d  lateral offset from the centreline, POSITIVE TO THE RIGHT
 *
 * The road itself may curve; `RoadGeometry` maps (s, d) to the plane. The
 * simulation and the planner never need to know that it does, beyond reading
 * the curvature for speed adaptation.
 */

#include "core/TypeDefs.hpp"
#include <array>
#include <string>

namespace adas {

// ═══════════════════════════════════════════════════════════════════════════
//  Signal Bus IDs — "<component>/<signal>"
// ═══════════════════════════════════════════════════════════════════════════

namespace signal {
    constexpr const char* SCENARIO_CONFIG   = "Scenario/Config";
    constexpr const char* ROAD_GEOMETRY     = "EnvironmentModel/RoadGeometry";
    constexpr const char* ROAD_FEATURES     = "EnvironmentModel/RoadFeatures";
    constexpr const char* OBJECT_LIST       = "EnvironmentModel/ObjectList";
    constexpr const char* BEST_TRAJECTORY   = "Planner/BestTrajectory";
    constexpr const char* PLANNER_DECISION  = "Planner/DecisionText";
    constexpr const char* CONTROL_COMMAND   = "Planner/ControlCommand";   ///< E2E protected
    constexpr const char* EGO_STATE         = "EgoVehicle/EgoState";
    constexpr const char* HUD_STATE         = "Hud/HudState";
} // namespace signal

// ═══════════════════════════════════════════════════════════════════════════
//  Scenario Configuration
// ═══════════════════════════════════════════════════════════════════════════

enum class ScenarioType : uint8 {
    HIGHWAY_CRUISE,
    CITY_DRIVING,
    EMERGENCY_BRAKE,
    LANE_CHANGE,
    TRAFFIC_JAM,
    PEDESTRIAN_CROSSING,
    INTERSECTION,
    HIGHWAY_MERGE,
    COUNT
};

struct ScenarioConfig {
    std::string  name;
    ScenarioType type             = ScenarioType::HIGHWAY_CRUISE;
    float32      initial_speed    = 60.0f;   ///< km/h
    float32      speed_limit      = 100.0f;  ///< km/h
    int          traffic_density  = 5;       ///< 0–10
    boolean      has_intersection = false;   ///< Signalised intersections on the route
    float32      curve_intensity  = 0.0f;    ///< 0 = straight; peak curvature = 0.02 * intensity [1/m]
    std::string  description;

    /// Increments every time a scenario (re)starts. Every component resets its
    /// world state when this changes, so a restart of the SAME scenario works too.
    uint32       run_id           = 0;
    uint32       seed             = 1;       ///< Seed for everything random in this run
    float32      elapsed          = 0.0f;    ///< Seconds since this run started
    float32      duration         = 0.0f;    ///< Value of `elapsed` at which auto-cycle moves on; 0 = never
};

// ═══════════════════════════════════════════════════════════════════════════
//  Road
// ═══════════════════════════════════════════════════════════════════════════

/// One sample of the road centreline in the plane.
/// Plane frame: x = right, y = forward at heading 0. Heading is positive
/// clockwise (to the right): tangent = (sin h, cos h), right = (cos h, -sin h).
struct RoadSample {
    float32 s         = 0.0f;
    float32 x         = 0.0f;
    float32 y         = 0.0f;
    float32 heading   = 0.0f;
    float32 curvature = 0.0f;   ///< d(heading)/ds, positive = right-hand bend
};

constexpr size_t  kMaxRoadSamples = 288;
constexpr float32 kRoadSampleStep = 2.0f;

/// Window of the road around the ego vehicle, uniformly sampled every
/// kRoadSampleStep metres. Query it through world/RoadMath.hpp.
struct RoadGeometry {
    std::array<RoadSample, kMaxRoadSamples> samples{};
    size_t count = 0;
};

enum class TrafficLightState : uint8 { GREEN, YELLOW, RED };

/// Signalised intersection. Traffic must stop before stop_line_s; the crossing
/// road occupies [stop_line_s + 6, stop_line_s + 20].
struct Intersection {
    float32           stop_line_s    = 0.0f;
    TrafficLightState state          = TrafficLightState::GREEN;
    float32           time_to_change = 0.0f;   ///< Seconds until the next state change
};

/// Zebra crossing, 4 m wide, centred on s. Vehicles stop 3 m before its near edge.
struct Crosswalk {
    float32 s        = 0.0f;
    boolean occupied = false;   ///< A pedestrian is on the carriageway or stepping onto it
};

/// On-ramp with a parallel acceleration lane centred on d = kRampLaneCenter.
struct OnRamp {
    float32 start_s = 0.0f;   ///< Acceleration lane begins (full width)
    float32 end_s   = 0.0f;   ///< Acceleration lane ends — merging traffic must be gone by here
};

/// Speed-limit sign standing at the right-hand edge of the road.
struct SpeedSign {
    float32 s         = 0.0f;
    int     value_kph = 0;
};

struct RoadFeatures {
    std::array<Intersection, 4> intersections{};  size_t intersection_count = 0;
    std::array<Crosswalk, 4>    crosswalks{};     size_t crosswalk_count    = 0;
    std::array<OnRamp, 4>       ramps{};          size_t ramp_count         = 0;
    std::array<SpeedSign, 8>    signs{};          size_t sign_count         = 0;
};

// ═══════════════════════════════════════════════════════════════════════════
//  Objects
// ═══════════════════════════════════════════════════════════════════════════

enum class ObjectClass : uint8 {
    CAR        = 0,
    BUS        = 1,
    TRUCK      = 2,
    BIKE       = 3,   ///< Motorcycle
    PEDESTRIAN = 4
};

/// `s`/`d` (and `x`/`y`) refer to the geometric CENTRE of the object.
struct ObjectData {
    uint32      id            = 0;      ///< Stable for the lifetime of the object, never 0
    ObjectClass class_id      = ObjectClass::CAR;
    uint32      variant       = 0;      ///< Random, stable; the renderer picks model/colour from it

    float32     s             = 0.0f;   ///< Along the road
    float32     d             = 0.0f;   ///< Lateral, positive right
    float32     y             = 0.0f;   ///< s relative to the ego centre
    float32     x             = 0.0f;   ///< d relative to the ego centre

    float32     length        = 0.0f;   ///< Extent along its own heading
    float32     width         = 0.0f;
    float32     height        = 0.0f;

    float32     yaw           = 0.0f;   ///< Relative to the road tangent, positive clockwise
    float32     speed         = 0.0f;   ///< Velocity along s [m/s]
    float32     lateral_speed = 0.0f;   ///< Velocity along d [m/s]
    float32     accel         = 0.0f;   ///< Along s [m/s²]

    int         lane          = -1;     ///< 0..3, kRampLane, or -1 when not in a lane
    int         target_lane   = -1;     ///< != lane while changing lanes
    boolean     braking       = false;  ///< Brake lights on
    int         indicator     = 0;      ///< -1 left, 0 off, +1 right
};

constexpr size_t kMaxObjects = 64;

/// Objects within [-80 m, +260 m] of the ego vehicle.
struct ObjectList {
    std::array<ObjectData, kMaxObjects> objects{};
    size_t  count    = 0;
    boolean is_valid = false;
};

// ═══════════════════════════════════════════════════════════════════════════
//  Ego Vehicle
// ═══════════════════════════════════════════════════════════════════════════

constexpr float32 kEgoLength = 4.6f;
constexpr float32 kEgoWidth  = 1.85f;
constexpr float32 kEgoHeight = 1.5f;

struct EgoState {
    float32 speed_kph         = 0.0f;
    float32 speed_limit       = 0.0f;    ///< km/h
    boolean autopilot_engaged = false;
    int     scenario_index    = 0;       ///< Current scenario (0–7)
    float32 world_y           = 0.0f;    ///< s of the vehicle centre
    float32 lane_x            = 0.0f;    ///< d of the vehicle centre
    float32 accel             = 0.0f;    ///< Longitudinal [m/s²], negative = braking
    float32 lateral_speed     = 0.0f;    ///< Along d [m/s]
    float32 yaw               = 0.0f;    ///< Relative to the road tangent, positive clockwise
    boolean braking           = false;   ///< Brake lights on
    int     indicator         = 0;       ///< -1 left, 0 off, +1 right
    boolean safe_stop         = false;   ///< Braking on its own: control command lost or corrupt
};

// ═══════════════════════════════════════════════════════════════════════════
//  Planner Output
// ═══════════════════════════════════════════════════════════════════════════

enum class Maneuver : uint32 {
    KEEP_LANE         = 0,
    LANE_CHANGE_LEFT  = 1,
    LANE_CHANGE_RIGHT = 2,
    EMERGENCY_BRAKE   = 3
};

constexpr size_t kMaxTrajectoryPoints = 50;

struct TrajectoryPoint {
    float32 x = 0.0f;    ///< d, ABSOLUTE (same frame as EgoState::lane_x)
    float32 y = 0.0f;    ///< s relative to the ego vehicle
    float32 v = 0.0f;    ///< Planned speed [m/s]
};

/// The path the ego vehicle is going to drive, starting at its current position.
struct Trajectory {
    std::array<TrajectoryPoint, kMaxTrajectoryPoints> points{};
    size_t      point_count  = 0;
    float32     cost         = 0.0f;
    int         target_lane  = 0;
    float32     target_speed = 0.0f;   ///< [m/s]
    Maneuver    maneuver     = Maneuver::KEEP_LANE;
    boolean     valid        = false;
    std::string description;
};

/// Actuator request, planner → vehicle. Safety relevant, so it only ever
/// travels inside a SafePacket. Four 32-bit members: no padding, which the
/// byte-wise CRC relies on.
struct ControlCommand {
    float32  accel         = 0.0f;                 ///< Longitudinal request [m/s²]
    float32  lateral_accel = 0.0f;                 ///< Lateral request along d [m/s²]
    float32  target_speed  = 0.0f;                 ///< Informational [m/s]
    Maneuver maneuver      = Maneuver::KEEP_LANE;
};
static_assert(sizeof(ControlCommand) == 16, "ControlCommand must not contain padding");

/// Wrapper for data protected by the E2E mechanism (safety/E2EProtection.hpp).
/// T must be trivially copyable and free of padding.
template <typename T>
struct SafePacket {
    uint8 sequence_counter = 0;   ///< 4-bit counter
    T     payload{};
    uint8 crc = 0;                ///< CRC-8 over the counter and the payload
};

// ═══════════════════════════════════════════════════════════════════════════
//  HUD
// ═══════════════════════════════════════════════════════════════════════════

enum class AdasState : uint8 {
    INACTIVE,
    CRUISE,              ///< Free driving at the target speed
    FOLLOWING,           ///< ACC: speed set by a lead vehicle
    STOPPING,            ///< Coming to / holding a stop for a light, crossing or queue
    LANE_CHANGE_LEFT,
    LANE_CHANGE_RIGHT,
    AEB_WARNING,         ///< Forward collision warning
    AEB_ACTIVE,          ///< Automatic emergency braking
    SAFE_STOP            ///< Degraded: control path failed its E2E check
};

constexpr float32 kNoTtc = 99.0f;

struct HudState {
    AdasState   state           = AdasState::INACTIVE;
    float32     set_speed_kph   = 0.0f;
    uint32      lead_id         = 0;        ///< ObjectData::id of the lead object, 0 = none
    float32     lead_gap        = 0.0f;     ///< Bumper to bumper [m]
    float32     lead_speed_kph  = 0.0f;
    float32     time_gap        = 0.0f;     ///< lead_gap / ego speed [s]
    float32     ttc             = kNoTtc;   ///< Time to collision [s]
    int         gap_metres      = 0;        ///< lead_gap as displayed: steadied, the same number wherever it appears
    int         gap_tenths      = 0;        ///< time_gap as displayed [0.1 s]
    std::string headline;                   ///< e.g. "Following", "Changing lane left"
    std::string detail;                     ///< e.g. "42 m · 1.8 s gap"
};

} // namespace adas

#endif // ADAS_DATA_MODELS_HPP
