#ifndef MILES_ROAD_LANES_VOTES_HPP
#define MILES_ROAD_LANES_VOTES_HPP

#include "lanes_marks.hpp"
#include <array>

namespace miles {
namespace lanes {

/**
 * Finds the point where the stripes of a straight road meet without knowing how
 * the camera is mounted. Every stripe votes for all points on its extension;
 * votes of the last seconds are kept.
 */
class VanishingVotes {
public:
    void reset();
    /// `age` is the time since the last call [s]: old votes fade.
    void add(const std::vector<Segment>& segments, float age);
    /// Direction (p, q) in the camera; false while stripes disagree or point to one side only.
    bool find(float& p, float& q, float& confidence) const;

private:
    static constexpr int   kCells = 88;
    static constexpr float kCell  = 0.008f;            // 0.46 degrees
    static constexpr float kEdge  = kCells * kCell / 2;
    static constexpr int   kKeep  = 1024;

    struct Kept { Segment s; float weight; };
    std::array<float, kCells * kCells> votes_{}, lean_{}, lean2_{};   ///< Sums of w, w*angle, w*angle²
    std::array<Kept, kKeep> kept_{};
    int   next_ = 0;
};

} // namespace lanes
} // namespace miles

#endif
