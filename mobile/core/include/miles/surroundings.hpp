#ifndef MILES_SURROUNDINGS_HPP
#define MILES_SURROUNDINGS_HPP

/**
 * @file surroundings.hpp
 * @brief The road and what stands beside it: surface, junctions, traffic lights, lamps, buildings, trees.
 *
 * Standing things are seen in many pictures while we drive past. They are collected in a map that
 * moves with the car, so a slow or uncertain look now and then is enough. Same rule as everywhere:
 * what was not seen stays empty.
 */

#include "miles/types.hpp"
#include <atomic>
#include <memory>
#include <string>

namespace miles {

/// What a picture element shows. Order = output channels of the scene network.
enum class Surface : uint8_t {
    ROAD,            ///< Everything cars drive on, junctions and side roads too
    MARKING,         ///< Lines and arrows on it
    CROSSING,        ///< Zebra crossing
    SIDEWALK,        ///< And cycle paths beside the road
    PARKING,
    GREEN,           ///< Grass, earth, fields
    TREE,            ///< Trees and bushes
    BUILDING,
    BARRIER,         ///< Walls, fences, guard rails, kerbs of concrete
    POLE,            ///< Masts of lamps, signs and lights
    TRAFFIC_LIGHT,
    SIGN,
    MOVING,          ///< Vehicles and people
    SKY,
    OTHER,           ///< Own car, dirt, unknown
    LAMP,            ///< Head of a street lamp; sometimes the back of a traffic light
    COUNT
};

enum class LightColour : uint8_t { UNKNOWN, RED, RED_YELLOW, YELLOW, GREEN, OFF };

/// A traffic light found in one picture.
struct SeenLight {
    Box         box;                          ///< Housing, pixels of the upright picture
    float       score  = 0;
    LightColour colour = LightColour::UNKNOWN;
    float       colour_score = 0;
    int8_t      arrow  = 0;                   ///< -1 left, 0 none or straight on, +1 right
    bool        dark   = false;               ///< Seen at night, when many things shine: its colour needs more evidence
};

/// Everything the scene network says about one picture.
struct SceneLook {
    int   columns = 0, rows = 0;              ///< Of the label field
    Box   area;                               ///< Part of the upright picture it covers [px]
    std::vector<uint8_t> surface;             ///< Surface, row by row, top left first
    std::vector<uint8_t> score;               ///< Probability of it, 0..255
    std::vector<SeenLight> lights;
    /// How far away what is seen there is: times the focal length of the picture [px] it is the distance straight
    /// ahead [m]. 0 = not known, also for the sky, which has none. Empty if the network does not tell it.
    std::vector<float> range;
};

/// The ground around the car as a field of square cells. The field is fixed to the road and does not turn
/// with the car; x, y and heading say where it lies now.
struct GroundMap {
    float cell    = 0.4f;                     ///< Edge of a cell [m]
    int   columns = 0, rows = 0;              ///< Along the v and the u axis of the field
    float x = 0, y = 0;                       ///< Corner of cell (0, 0) in the vehicle frame [m]
    float heading = 0;                        ///< Direction of the u axis (rows) in the vehicle frame, clockwise [rad]
    std::vector<uint8_t> surface;             ///< Surface, OTHER = not seen
    std::vector<uint8_t> sure;                ///< 0..255
    uint32_t version = 0;                     ///< Changes with the content, so the display uploads only what is new
};

/// A version that no other ground of this program has: the display may change between a drive, the demo and trips.
inline uint32_t newGroundVersion() {
    static std::atomic<uint32_t> last{0};
    return ++last;
}

enum class ThingKind : uint8_t { TRAFFIC_LIGHT, STREET_LAMP, POLE, SIGN, TREE, BUILDING, BARRIER, COUNT };

/// Something that stands beside or above the road. Vehicle frame, x from the lens.
struct Thing {
    uint32_t    id     = 0;
    ThingKind   kind   = ThingKind::POLE;
    float       x = 0, y = 0;                 ///< Middle of its foot; of a building or barrier: of the side facing the road [m]
    float       bottom = 0;                   ///< Of the visible part above the road, e.g. the housing of a light [m]
    float       width = 0.3f, depth = 0.3f, height = 3;    ///< [m]; height above the road
    /// Clockwise [rad]. Of lights and signs: where the face looks to, about pi = back at us. Of buildings and barriers:
    /// along the wall, with the body to the RIGHT of it.
    float       heading = 0;
    float       confidence = 0;               ///< 0..1
    LightColour colour = LightColour::UNKNOWN;
    int8_t      arrow  = 0;
    bool        ours   = false;               ///< Traffic light that is meant for our lane, as far as can be seen
    /// Traffic light: where the picture shows its housing. That is seen better than the place on the road is known.
    /// right, down: beyond the middle of the place above, relative to x; height: which it seems to have at that distance [m],
    /// 0 = the last pictures do not show it.
    struct Sight { float right = 0, down = 0, height = 0; } sight;
};

/// A road that leaves ours or crosses it.
struct RoadArm {
    float x = 0, y = 0;                       ///< Middle of its mouth at the edge of our road [m]
    float heading = 0;                        ///< Leading away from us, clockwise [rad]
    float width   = 0;                        ///< [m]
    float confidence = 0;
};

enum class EdgeKind : uint8_t { UNKNOWN, KERB, GREEN, BARRIER, PARKED, PAINTED };

/// Where the drivable surface ends on one side of us. Also there when a road has no lane lines.
struct RoadEdge {
    struct Point { float x = 0, y = 0, sigma = 0; };       ///< sigma: one standard deviation across the edge [m]
    std::vector<Point> points;                ///< From near to far, about every 2 m; a gap = mouth of a side road
    std::vector<uint8_t> open;                ///< 1 = no edge between this point and the next one
    EdgeKind kind = EdgeKind::UNKNOWN;        ///< Of the next 20 m
    float confidence = 0;                     ///< 0 = not seen
};

/// Collected over the last seconds. Never changed once it is published.
struct Surroundings {
    Time t = 0;                               ///< All places are those of this moment
    /// Where the car is in axes that lie still on the road, u ahead and v to the right at the start: so two maps
    /// can be compared. Other axes have another number. 0 = not given.
    uint32_t axes = 0;
    double   u = 0, v = 0;                    ///< [m]
    float    turned = 0;                      ///< Clockwise since the start, not limited [rad]
    std::shared_ptr<const GroundMap> ground;
    std::vector<Thing>   things;
    std::vector<RoadArm> arms;
    RoadEdge left, right;                     ///< Outer edges of our road, all its lanes included
};

/// Runs the scene network. Not thread-safe: use one instance per thread.
class SceneReader {
public:
    SceneReader();
    ~SceneReader();
    bool load(const std::string& model_path, int threads);
    bool loaded() const;
    int  width() const;               ///< Of the pictures the network gets [px], 0 = not loaded
    /// Looks once. False if nothing could be computed.
    bool run(const Image& image, SceneLook& out);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Collects looks from many places into one map of the surroundings.
class SurroundingsMap {
public:
    SurroundingsMap();
    ~SurroundingsMap();
    /// `ego` and `pose` at the time of the picture. Without a valid pose or speed nothing is entered.
    void update(Time t, const Intrinsics& cam, const CameraPose& pose, const EgoMotion& ego,
                const LaneState& lanes, const std::vector<Track>& tracks, const SceneLook& look);
    /// State at the last update; null before the first one.
    std::shared_ptr<const Surroundings> current() const;
    void reset();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// The same surroundings seen after driving on for `dt` seconds.
void advance(Surroundings& s, float speed, float yaw_rate, float dt);

/// Puts what the road network says about the edges (RoadLook::left and right) into `s`. Both must belong to
/// the same moment: advance() the older one first. The map decides where they differ, and alone about
/// gaps and side roads; where it shows no edge, points that the network is sure of are added.
void joinEdges(Surroundings& s, const RoadEdge& left, const RoadEdge& right);

} // namespace miles

#endif // MILES_SURROUNDINGS_HPP
