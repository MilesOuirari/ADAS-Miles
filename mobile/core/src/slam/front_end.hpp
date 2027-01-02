#ifndef MILES_SLAM_FRONT_END_HPP
#define MILES_SLAM_FRONT_END_HPP

/// @file front_end.hpp
/// @brief From pictures to tracks. One thread. Work package 2.

#include "slam/tracks.hpp"
#include "miles/types.hpp"
#include <array>
#include <memory>
#include <vector>

namespace miles::slam {

/// Gray picture at half size, upright. Owned by whoever holds it.
struct HalfPicture {
    Time       t = 0;
    Intrinsics cam;                                 ///< Of the half picture
    int        rotation = 0;                        ///< As Picture::rotation: tells which way the rows of the sensor ran
    float      exposure = 0, readout = 0;           ///< [s]
    std::vector<uint8_t> gray;                      ///< cam.width x cam.height
};

/// Halves and turns the gray plane of a camera picture. False: description makes no sense.
bool halve(const Picture& picture, HalfPicture& out);

/// Turn of the CAMERA from the last picture to this one by the gyroscope, row by row: a point m of the last picture lies at turn * m.
using Turn3 = std::array<double, 9>;

class FrontEnd {
public:
    FrontEnd();
    ~FrontEnd();
    void reset();                                   ///< New ids go on counting
    void setTier(int tier);                         ///< 0: 100 corners, 1: 150, 2: up to 250 when many get lost
    /// The result belongs to the front end and is valid until the next call.
    const Tracks& next(const HalfPicture& picture, const Turn3& turn);
    float trackMs() const;
    float cornersMs() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles::slam

#endif
