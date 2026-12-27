#ifndef MILES_DEMO_SENSOR_HPP
#define MILES_DEMO_SENSOR_HPP

#include "data/DataModels.hpp"
#include "miles/types.hpp"
#include <vector>

namespace miles::demo {

/// What the simulator knows at one moment.
struct World {
    const adas::EgoState&     ego;
    const adas::ObjectList&   objects;
    const adas::RoadGeometry& road;
    const adas::RoadFeatures& features;
};

/**
 * Turns the simulator's perfect knowledge into what the app would see with a
 * phone behind the windscreen: only road users in front, within about 80 m and
 * not hidden behind others, with small slow errors, shown after a short delay.
 */
class Sensor {
public:
    explicit Sensor(uint32_t seed) : seed_(seed) {}

    /// One step of `dt` seconds. `turning` = own yaw rate, `slip` = own direction against the road.
    void look(const World& w, float turning, float slip, float dt);
    void lookAway();                            ///< Nothing in sight any more
    void newRoad();                             ///< The simulator starts again, in the usual lane

    const std::vector<Track>& tracks() const { return tracks_; }      ///< Nearest first
    const LaneState&          lanes()  const { return lanes_; }
    uint32_t                  lead()   const { return lead_; }

private:
    struct Seen {
        uint32_t known_as = 0;      ///< Number in the simulator
        Track    track;
        float    visible = 0;       ///< Time in sight before it counts as found [s]
        float    trust   = 0;       ///< Time the conditions for `reliable` hold [s]
        double   phase   = 0;       ///< Of its measuring errors
        bool     in_sight = false;
        bool     along    = true;   ///< Drives in our direction, more or less
    };

    void measure(const World& w, float turning, float slip, float dt);
    void publish();
    void readLanes(const World& w, float slip, float dt);

    uint32_t seed_;
    uint32_t next_id_ = 1;
    double   time_    = 0;
    int      lane_    = 2;
    float    sight_[4] = {};        ///< How well each of the four lines is seen, 0..1
    std::vector<Seen>  seen_;
    std::vector<Track> tracks_;
    LaneState          lanes_;
    uint32_t           lead_ = 0;
};

} // namespace miles::demo

#endif
