#ifndef MILES_DEMO_TOWN_HPP
#define MILES_DEMO_TOWN_HPP

#include "data/DataModels.hpp"
#include "miles/surroundings.hpp"
#include <vector>

namespace miles::demo {

enum class Land : uint8_t { TOWN, COUNTRY, MOTORWAY };

/// Where the lens of the phone is, in axes that lie still for the whole demo.
struct Place { double u = 0, v = 0, turned = 0; };

/**
 * What stands beside the simulator's roads. The simulator knows junctions, traffic lights and zebra crossings;
 * houses, trees, lamps and side roads are invented, always the same ones for the same number.
 * The roads of the scenes and the links between them are laid one behind the other, so nothing jumps while we drive.
 */
class Town {
public:
    explicit Town(uint32_t seed) : seed_(seed) {}

    /// The road of a new scene. Its place `s`, `d`, seen in the direction of `slip` against the road, lies at `at`.
    void layRoad(const adas::RoadGeometry& road, const adas::RoadFeatures& features, Land land, float s, float d, float slip, const Place& at);
    /// An empty road of `length` for the way between two scenes. The points lie kRoadSampleStep apart, the first one here
    /// and the last one beyond its end. We are `from` beside the middle of the wide road it begins at, `to` where it ends.
    void layLink(const std::vector<Place>& points, float length, float from, float to);
    /// The road we are on goes no further than here: another one begins.
    void endRoad(float s);
    /// The simulator shows a new part of its road.
    void follow(const adas::RoadGeometry& road, const adas::RoadFeatures& features);

    Place place(float s, float d, float slip) const;           ///< Of a place on the newest road of a scene
    /// The surroundings as seen from `at`, for the display time `t`. `now` = own clock, never set back.
    std::shared_ptr<const Surroundings> look(double now, Time t, const Place& at);
    /// People on the pavements, as further road users of the simulator.
    void addPeople(adas::ObjectList& list, float s, float time) const;

private:
    struct Junction { float line; adas::TrafficLightState state; };
    struct Strip {
        uint32_t           number = 0;
        Land               land = Land::COUNTRY;
        adas::RoadGeometry road;
        double             u = 0, v = 0, turn = 0;         ///< Origin and direction of the simulator's plane in our axes
        float              begin = -1e6f, end = 1e6f;      ///< Part of it that exists [m]
        bool               link = false;
        float              from = 0, to = 0;
        std::vector<Junction> junctions;
        std::vector<float> crosswalks;
        std::vector<adas::OnRamp> ramps;
        std::vector<adas::SpeedSign> signs;
        double             since = 0;                      ///< Known since [s]
    };
    struct Spot { double u, v, turned; };

    static Spot spot(const Strip& r, float s, float d);
    static bool find(const Strip& r, double u, double v, size_t& hint, float& s, float& d);
    static float edge(const Strip& r, float s, int side);  ///< Of the road, from its middle [m]
    static void  note(Strip& r, const adas::RoadFeatures& f);
    uint32_t dice(const Strip& r, int slot, int side, uint32_t what) const;
    bool     sideRoad(const Strip& r, int slot, int side) const;
    float    house(const Strip& r, int slot, int side) const;      ///< Its width, 0 = none
    static bool mouth(const Strip& r, float s, float room);        ///< At a junction or closer to it than `room`
    Surface  surface(const Strip& r, float s, float d) const;
    void     ground(Surroundings& out, const Place& at);
    void     things(Surroundings& out, const Strip& r, const Place& at) const;
    void     edges(Surroundings& out, const Place& at) const;

    uint32_t           seed_;
    uint32_t           roads_ = 0;
    std::vector<Strip> strips_;                            ///< Oldest first, the one we are on and what is around it
    double             now_ = 0;

    bool                 laid_ = false;                    ///< The field below fits to the strips
    double               corner_u_ = 0, corner_v_ = 0, along_ = 0;
    std::vector<uint8_t> field_;
};

} // namespace miles::demo

#endif
