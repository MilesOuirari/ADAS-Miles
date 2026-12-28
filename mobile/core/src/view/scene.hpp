#ifndef MILES_VIEW_SCENE_HPP
#define MILES_VIEW_SCENE_HPP

/**
 * @file scene.hpp
 * @brief What is on the display right now: measurements turned into calm motion.
 *
 * Measurements arrive 10 to 15 times per second, carry noise and jump. Between
 * them everything moves on with its known speed; differences are closed
 * smoothly. What cannot be the same thing any more (a jump, a changed class) is
 * faded out and in instead of sliding across the road. No OpenGL here.
 */

#include "math.hpp"
#include "models.hpp"
#include "miles/types.hpp"

#include <vector>

namespace miles::view {

// Sizes of the own car, fixed because LiveState does not carry the car profile.
constexpr float kLensToBumper = 1.70f;        ///< Default of VehicleShape [m]
constexpr float kOwnLength    = 4.78f;
constexpr float kOwnCentre    = kLensToBumper - 0.5f * kOwnLength;   ///< x of its middle

constexpr float kFadeTime = 0.3f;             ///< [s]

/// One road user as drawn. Position in the vehicle frame: x forward from the lens, y right.
struct Actor {
    uint32_t id = 0;               ///< 0 = no longer measured, fading out
    ObjClass cls = ObjClass::CAR;
    ModelId  model = ModelId::CAR;
    V2    pos, vel;                ///< Centre of the body, relative speed
    float heading = 0;             ///< Where it faces, clockwise from straight ahead [rad]
    float front = 0;               ///< 1: it is known which end is the front; 0: drawn without front and rear, `heading` may be the other way round
    float length = 4.4f, width = 1.8f, height = 1.5f;
    float alpha = 0;               ///< 0..1, fades
    float certainty = 0;           ///< 0..1, follows Track::reliable
    float brake = 0;               ///< Rear lamps, 0..1
    float lead = 0;                ///< Marked as the vehicle ahead, 0..1
    float focus = 0;               ///< Named by an alert, 0..1
    float travelled = 0;           ///< For wheels and steps [m]
    float speed = 0;               ///< Over the ground, negative = backwards [m/s]

    V2    ground;                  ///< Smoothed speed over the ground, in our axes
    float other_class = 0;         ///< How long another class was reported [s]
    float turned_round = 0;        ///< How long the opposite direction was reported [s]
    float turning = 0;             ///< How fast it turns over the ground, clockwise [rad/s]
    bool  faces = false;           ///< Its direction is measured, down to front and rear
    bool  seen = false;            ///< In the current state
};

struct ShownLine {
    LaneLine line;
    float alpha = 0;               ///< 0..1, follows the confidence
    float dash = 0;                ///< 0 solid .. 1 dashed
    float own = 0;                 ///< 1 = border of the own lane
    float warn = 0;                ///< The car drifts over it, 0..1
    bool  seen = false;
};

class Scene {
public:
    /// `state` may be null. Values that are not finite are ignored. `dt`: real time since the last picture.
    void update(const LiveState* state, float dt);
    void clear();

    const std::vector<Actor>&     actors() const { return actors_; }
    const std::vector<ShownLine>& lines()  const { return lines_; }

    // Own movement, smoothed.
    float  speed = 0, accel = 0, lateral = 0;
    float  curvature = 0;          ///< Of the own path [1/m]
    float  yaw_rate = 0;           ///< As measured, 0 if unknown [rad/s]
    float  brake = 0;              ///< Own rear lamps
    double travelled = 0;          ///< [m]
    double time = 0;               ///< Runs while something is shown [s]
    float  moved = 0;              ///< Time that passed in the scene since the last picture, other than on the wall clock in a replay [s]
    bool   jumped = false;         ///< Another moment of a replay: nothing continues from the last picture

    // Surface between the outermost known lines.
    V4     left_edge{-1.8f, 0, 0, 0}, right_edge{1.8f, 0, 0, 0};
    float  road_reach = 0;         ///< [m]
    float  road_alpha = 0;

    // Path ribbon and colour of the assistance layer.
    float  path_length = 0;        ///< From the own bumper [m]
    float  path_alpha = 0;
    float  alert[3] = {};          ///< Weight of INFO, CAUTION and CRITICAL, 0..1

    /// Expected lateral position `x` metres ahead of the lens.
    float pathAt(float x) const;
    /// Direction of the road there [rad].
    float roadHeading(float x) const;

private:
    void updateOwn(const LiveState* s, float dt, bool snap);
    void updateLines(const LiveState* s, float dt, bool snap);
    void updateActors(const LiveState* s, float dt, bool snap);
    void updatePath(const LiveState* s, float dt, bool snap);

    std::vector<Actor>     actors_;
    std::vector<ShownLine> lines_;
    Time  last_ = 0;
    bool  known_ = false;          ///< The previous image had a state
    float lanes_ = 0;              ///< Path follows the lane, 0..1
    V4    lane_centre_;
};

} // namespace miles::view

#endif // MILES_VIEW_SCENE_HPP
