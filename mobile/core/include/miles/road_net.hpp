#ifndef MILES_ROAD_NET_HPP
#define MILES_ROAD_NET_HPP

/**
 * @file road_net.hpp
 * @brief Lane lines, road edges and the vehicle ahead, read by one network from two pictures.
 *
 * It also works where no line is painted. For the vehicle ahead it is a second opinion: it does not say which
 * car in the picture it means, so the live warning stays with the tracker. Origin and licence: mobile/models/ROAD_NET.md.
 */

#include "miles/surroundings.hpp"
#include "miles/types.hpp"
#include <array>
#include <memory>
#include <string>

namespace miles {

/// The vehicle that limits our speed. Vehicle frame, but x from the LENS to its nearest end.
struct RoadLead {
    float probability = 0;                    ///< That there is one, 0..1
    float x = 0, y = 0;                       ///< [m]
    float vx = 0;                             ///< Relative speed, negative = getting closer. From one look, so errors in common cancel [m/s]
    float accel = 0;                          ///< Of the vehicle, over ground [m/s²]
    float sigma_x = kInf, sigma_y = kInf;     ///< One standard deviation [m]
    float sigma_vx = kInf;                    ///< [m/s]
};

/// How the camera moved between the two pictures, seen in the picture alone.
struct RoadMotion {
    float speed = 0, speed_sigma = kInf;      ///< [m/s]
    float yaw_rate = 0;                       ///< [rad/s]
    float yaw = 0, pitch = 0;                 ///< What is left of the mounting angles: add them to CameraPose [rad]. Only above 5 m/s
};

/// Everything read from one pair of pictures. Places are those of the newer one.
struct RoadLook {
    Time       t = 0;
    LaneState  lanes;                         ///< confidence = probability of the line; `dashed` is not known
    std::array<float, 4> lane_sigma{{kInf, kInf, kInf, kInf}};    ///< Of left2, left, right, right2 at 20 m [m]
    RoadEdge   left, right;                   ///< Ends of everything paved. `open` is never set: mouths of side roads are not known
    RoadLead   lead;
    RoadMotion motion;
    float      height = 1;                    ///< Real height of the lens / height the network assumed. Already used for all places
};

/// Not thread-safe: use one instance per thread.
class RoadNet {
public:
    RoadNet();
    ~RoadNet();
    /// `path` is the .tflite file, see Net.
    bool  load(const std::string& path, int threads);
    bool  loaded() const;
    void  reset();                            ///< After a gap or when the phone was moved
    /// Give it every analysed picture, at least 5 per second. False if nothing could be computed, also as
    /// long as no picture about 0.2 s older is there.
    bool  run(const Picture& picture, const CameraPose& pose, RoadLook& out);
    float milliseconds() const;               ///< Typical time of the network
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
