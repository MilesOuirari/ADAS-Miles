#ifndef MILES_SLAM_TRACKS_HPP
#define MILES_SLAM_TRACKS_HPP

/// @file tracks.hpp
/// @brief What the picture side hands to the estimator. Nobody else uses it.

#include "miles/types.hpp"
#include <cstdint>
#include <vector>

namespace miles::slam {

/// One corner in one picture, lens distortion already taken out.
struct Track {
    uint32_t id = 0;                                ///< Given once per start of SLAM, never used again
    float    x = 0, y = 0;                          ///< (u - cx) / fx and (v - cy) / fy: right and down of the axis
    float    row = 0;                               ///< Where the sensor read it: -0.5 first row of the BUFFER, +0.5 last one
};

struct Tracks {
    Time     t = 0;                                 ///< Middle of the exposure of the middle row, clock of the camera
    float    readout = 0;                           ///< First to last row of the buffer [s], 0 = not known
    float    pixel = 1.0f / 475;                    ///< One pixel of the half picture as a share of the focal length
    bool     key = false;                           ///< Keep this picture in the window
    bool     still = false;                         ///< Flow of 90 % of ALL corners below 0.3 px over three pictures
    float    kept = 1;                              ///< Share of the corners of the picture before that were found again
    int      corners = 0;                           ///< Found in the picture at all: few = nothing to see
    std::vector<Track> seen;                        ///< Only those that agree with one rigid movement
};

} // namespace miles::slam

#endif
