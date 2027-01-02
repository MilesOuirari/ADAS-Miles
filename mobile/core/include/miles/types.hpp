#ifndef MILES_TYPES_HPP
#define MILES_TYPES_HPP

/**
 * @file types.hpp
 * @brief Data exchanged between the parts of the driving assistant core.
 *
 * Units are SI: metres, seconds, radians, m/s. Two frames are used:
 *  - Image:   pixels of the upright camera picture, u right, v down.
 *  - Vehicle: x forward, y to the RIGHT, z up. The origin is on the road
 *             below the camera. Heading and yaw rate are positive clockwise
 *             (turning right).
 */

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <memory>
#include <vector>

namespace miles {

/// Seconds on one monotonic clock shared by camera and sensors
/// (SystemClock.elapsedRealtimeNanos on Android).
using Time = double;

constexpr float kInf = std::numeric_limits<float>::infinity();

struct Vec3 { float x = 0, y = 0, z = 0; };

/// Pinhole model of the upright picture, in pixels.
struct Intrinsics {
    int   width = 0, height = 0;
    float fx = 0, fy = 0, cx = 0, cy = 0;
};

/// One camera picture (YUV 4:2:0). Memory belongs to the caller and is only
/// valid during the call. Handles planar and interleaved chroma.
struct Picture {
    Time           t = 0;             ///< Middle of the exposure
    Intrinsics     cam;               ///< Already matches the upright orientation
    int            rotation = 0;      ///< Clockwise degrees to turn the buffer upright: 0, 90, 180, 270
    int            width = 0, height = 0;   ///< Of the buffer, before turning
    const uint8_t *y = nullptr, *u = nullptr, *v = nullptr;
    int            y_stride = 0, uv_stride = 0, uv_step = 1;   ///< uv_step 2 = interleaved
    float          exposure = 0, readout = 0;  ///< Of the picture; first to last row of the buffer [s], 0 = not known
};

/// Upright 8-bit picture owned by the core. `rgb` is packed RGB, `gray` one byte per pixel.
struct Image {
    Time       t = 0;
    Intrinsics cam;
    std::vector<uint8_t> rgb, gray;
    int width()  const { return cam.width; }
    int height() const { return cam.height; }
};

struct Box {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float width()  const { return x1 - x0; }
    float height() const { return y1 - y0; }
};

enum class ObjClass : uint8_t { CAR, TRUCK, BUS, MOTORCYCLE, BICYCLE, PERSON, COUNT };

struct Detection {
    ObjClass cls       = ObjClass::CAR;
    float    score     = 0;
    Box      box;                   ///< Pixels of the upright picture
    bool     truncated = false;     ///< Touches the picture border: width is not usable
    bool     from_crop = false;     ///< Found in the enlarged view of the road ahead
    float    heading       = 0;     ///< Direction it faces, relative to the line of sight, clockwise; 0 = away from us [rad]
    float    heading_sigma = kInf;  ///< One standard deviation, infinite = not known [rad]
    float    length = 0, width = 0, height = 0;    ///< Real size as far as the network can tell, 0 = not known [m]
    /// Probability of 16 directions in equal steps, clockwise from "away from us", all 0 = not known. Front and rear of
    /// a parked car look alike: then two opposite ones are large, and `heading` is only the larger one. Where a picture
    /// cannot tell them apart at all, in the dark or far away, both have the same share.
    std::array<float, 16> facing{};
    bool     dark = false;          ///< Seen at night: its box wanders more, and so does what follows from it
};

/// How the camera sits in the car, estimated while driving.
struct CameraPose {
    float pitch    = 0;       ///< Positive = looking down [rad]
    float yaw      = 0;       ///< Positive = looking right of the driving direction [rad]
    float roll     = 0;       ///< Positive = camera turned clockwise seen from the seat; the horizon rises to the right [rad]
    float height   = 1.25f;   ///< Lens above the road [m]
    float progress = 0;       ///< 0..1; distances are only trustworthy from 1 on
    bool  valid    = false;   ///< progress reached 1 and the last checks agreed
};

/// Movement of the own car, fused from GPS, inertial sensors and barometer.
struct EgoMotion {
    Time  t            = 0;
    float speed        = 0;      ///< [m/s]
    float speed_sigma  = kInf;   ///< One standard deviation; infinite = speed unknown
    float accel        = 0;      ///< Longitudinal, without gravity [m/s²]
    float lateral      = 0;      ///< Lateral, positive to the right [m/s²]
    float yaw_rate     = 0;      ///< [rad/s]
    float pitch_offset = 0;      ///< Momentary nose-down angle relative to CameraPose::pitch [rad]
    float slope        = 0;      ///< Road gradient, positive uphill [m/m]
    bool  slope_valid  = false;
    bool  gps_ok       = false;
    double lat = 0, lon = 0;
    float altitude     = 0;      ///< [m]
    float heading      = 0;      ///< Clockwise from north [rad]
    float gps_accuracy = kInf;   ///< Horizontal [m]
};

/// y(x) = c0 + c1 x + c2 x² + c3 x³ in the vehicle frame.
struct LaneLine {
    float c0 = 0, c1 = 0, c2 = 0, c3 = 0;
    float x_begin = 0, x_end = 0;     ///< Range the line was seen in [m]
    float confidence = 0;             ///< 0 = not seen
    bool  dashed = false;
    float at(float x) const { return c0 + x * (c1 + x * (c2 + x * c3)); }
};

struct LaneState {
    LaneLine left, right;             ///< Borders of the own lane
    LaneLine left2, right2;           ///< Next lines outwards
    float    width = 0;               ///< Own lane, 0 = unknown [m]
    float    curvature = 0;           ///< Of the own path, positive = right bend [1/m]
    bool     valid = false;           ///< Both borders seen or safely inferred
    /// Expected lateral position of the own car after x metres.
    float pathAt(float x) const { return 0.5f * curvature * x * x; }
};

/// A road user followed over time. x is measured from the FRONT BUMPER of the
/// own car to the nearest point of the object.
struct Track {
    uint32_t id       = 0;
    ObjClass cls      = ObjClass::CAR;
    float    score    = 0;
    float    x        = 0;         ///< [m]
    float    y        = 0;         ///< Centre of the visible side, relative to the car's middle line [m]
    float    vx       = 0;         ///< Relative speed, negative = getting closer [m/s]
    float    vy       = 0;         ///< [m/s]
    float    ax       = 0;         ///< Relative acceleration [m/s²]
    float    sigma_x  = kInf;      ///< One standard deviation of x [m]
    float    sigma_vx = 0;         ///< One standard deviation of vx at the distance x, 0 = not given [m/s]
    float    ttc      = kInf;      ///< Time to contact from closing speed [s]
    float    width    = 1.8f, height = 1.5f, length = 4.4f;   ///< [m]
    float    age      = 0;         ///< Since first seen [s]
    float    unseen   = 0;         ///< Since last measured [s]
    bool     in_path  = false;     ///< Overlaps the own path
    bool     reliable = false;     ///< Independent distance cues agree
    bool     ttc_reliable = false; ///< Enough is known to warn: growth in the picture shows ttc on hilly roads and for any size
    /// A second look contradicts the danger: only road lies there, or it does not grow as it would if it came nearer.
    /// Looked at only when it begins to become dangerous; false also means that nobody looked.
    bool     refuted = false;
    float    heading       = 0;    ///< Direction it faces in the vehicle frame, clockwise; 0 = same as ours [rad]
    /// One standard deviation [rad]. Above 1: it is known how the vehicle stands, but not which end is the front, so `heading`
    /// may be the other way round. Infinite: nothing is known. Whoever draws it must not show a front that nobody saw.
    float    heading_sigma = kInf;
    /// The whole road user as a solid box on the road, turned by `heading`: its corners fill `box` in the picture.
    /// ahead, right: from the point (x, y) to the middle of its footprint. length 0 = not known.
    struct Body { float ahead = 0, right = 0, length = 0, width = 0, height = 0; } body;     ///< [m]
    Box      box;                  ///< Last measured, for the camera view
};

enum class SignSource : uint8_t { NONE, CAMERA };

struct SpeedLimit {
    int        kmh        = 0;     ///< 0 = unknown, -1 = no limit applies
    float      confidence = 0;
    float      distance   = 0;     ///< Driven since the sign [m]
    bool       wet_only   = false; ///< Extra plate "when wet"
    SignSource source     = SignSource::NONE;
};

enum class Sight : uint8_t { GOOD, REDUCED, BLIND };
enum class SightReason : uint8_t { NONE, DARK, GLARE, LOW_CONTRAST, COVERED, SHAKING };

struct Visibility {
    Sight       sight  = Sight::GOOD;
    SightReason reason = SightReason::NONE;
};

enum class AlertLevel : uint8_t { NONE, INFO, CAUTION, CRITICAL };
enum class AlertKind : uint8_t {
    NONE, CLOSING_IN, TOO_CLOSE, PERSON_AHEAD, SPEEDING, LANE_DRIFT, LEAD_MOVED, LIMITED_VIEW, COUNT
};

struct Alert {
    AlertKind  kind   = AlertKind::NONE;
    AlertLevel level  = AlertLevel::NONE;
    uint32_t   serial = 0;         ///< Increases with every new alert, so each sounds once
    Time       since  = 0;
    uint32_t   track  = 0;         ///< Road user it is about, 0 = none
};

struct Performance {
    float vision_fps = 0;          ///< Pictures analysed per second
    float latency_ms = 0;          ///< Exposure to finished result
    int   tier       = 1;          ///< 0 = saving power, 1 = normal, 2 = full
    float age        = 0;          ///< Of the newest analysed picture right now, from its exposure [s]
};

struct Surroundings;               // miles/surroundings.hpp

/// Everything the display, the recorder and the user interface need at one moment.
struct LiveState {
    Time       t = 0;
    bool       demo = false;       ///< Invented by the demo drive, not measured
    EgoMotion  ego;
    CameraPose pose;
    Intrinsics cam;                ///< Of the upright picture to which the boxes belong, width 0 = not known
    float      lens_to_bumper = 1.7f, lens_offset = 0;     ///< Where the lens is, see VehicleShape [m]
    LaneState  lanes;              ///< Relative to the middle of the own car, like the tracks
    std::vector<Track> tracks;     ///< Nearest first
    uint32_t   lead_id  = 0;       ///< Vehicle that limits our speed, 0 = none
    float      headway  = kInf;    ///< Time gap to the lead [s]
    SpeedLimit limit;
    Visibility view;
    Alert      alert;              ///< Most urgent one
    std::shared_ptr<const Surroundings> around;    ///< Road surface and standing things, null = nothing known
    Performance perf;

    const Track* lead() const {
        for (const Track& o : tracks) if (o.id == lead_id && lead_id) return &o;
        return nullptr;
    }
};

} // namespace miles

#endif // MILES_TYPES_HPP
