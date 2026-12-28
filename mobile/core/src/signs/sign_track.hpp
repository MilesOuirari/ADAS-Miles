#ifndef MILES_SIGNS_SIGN_TRACK_HPP
#define MILES_SIGNS_SIGN_TRACK_HPP

#include "sign_net.hpp"
#include <vector>

namespace miles {

/// Where the own car is on a plane that starts anywhere.
struct Spot {
    double driven = 0, x = 0, y = 0;        ///< [m]
    float  heading = 0;                     ///< [rad], clockwise
    float  speed = 0;                       ///< [m/s]
};

/// A sign the car has just passed, with everything that was learned on the way.
struct PassedSign {
    int    kmh = 0;                         ///< -1 = end of a limit
    bool   town = false;                    ///< Yellow sign where a town begins (50) or ends (-1)
    float  confidence = 0;                  ///< Share of the sightings that agree
    Plate  plate = PLATE_NONE;
    bool   plate_sure = true;
    float  right = 0;                       ///< Beside the camera, left is negative [m]
    float  height = 0;                      ///< Centre above the road [m]
    double driven = 0;                      ///< Where it stands on our way
    bool   sure = true;                     ///< false = hardly readable, only a hint that something stands there
};

/**
 * Follows signs from picture to picture and works out where they stand.
 *
 * A sign does not move. So its size and direction together with the own movement give its
 * real size and place, and whatever does not fit (stickers on lorries, reflections)
 * is dropped.
 */
class SignTracker {
public:
    void reset() { tracks_.clear(); }

    bool following() const;                 ///< Is a sign ahead that means something for us?

    /// One picture. Returns the signs that were passed since the last call.
    std::vector<PassedSign> update(const Intrinsics& cam, const CameraPose& pose, float pitch_offset, const Spot& car,
                                   const std::vector<Disc>& discs, const std::vector<Reading>& readings);
private:
    struct Look {                           ///< One sighting, for a sign of 1 m diameter or, if a board, height
        double x = 0, y = 0;                ///< Of the car
        double gx = 0, gy = 0;              ///< Way from the car to the sign on the plane
        float  up = 0;                      ///< Sign above the lens
        float  size = 0;                    ///< In pixels of a camera with kFocal
    };
    struct Track {
        bool    board = false;
        std::vector<Look> looks;
        Reading sum;                        ///< Weighted
        float  weight = 0, plate_weight = 0;
        std::array<int, kSignClasses>   votes{};
        std::array<float, kSignClasses> nearest{};      ///< Largest sighting with this answer
        double last_look = 0, last_seen = 0;      ///< Driven distance
        float  size = 0, misfit = 0;        ///< [m]
        double x = 0, y = 0;
        float  height = 0;
        void add(const Look& look, const Reading& reading);
        void fit(float camera_height);
    };
    bool judge(const Track& t, const Spot& car, PassedSign& out) const;

    std::vector<Track> tracks_;
};

} // namespace miles

#endif
