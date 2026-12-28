#ifndef MILES_WORLD_ROAD_SHAPE_HPP
#define MILES_WORLD_ROAD_SHAPE_HPP

#include "ground_field.hpp"
#include <vector>

namespace miles {
namespace world {

/// A road user that hides the ground: place on the map and half its size.
struct Cover { double u = 0, v = 0; float reach = 1; bool standing = false; };

/// What bounds the road on one side of a cross-section.
struct Side {
    enum State : uint8_t { UNSEEN, EDGE, OPEN };
    State   state = UNSEEN;
    float   off = 0;                       ///< Outwards from the middle line of the walk [m]; UNSEEN: road was seen this far
    float   sigma = 0;                     ///< [m]
    Surface beside = Surface::OTHER;
    bool    parked = false;                ///< Standing cars are the limit
};

struct Section {
    Place at;                              ///< On the walk, which stays inside the road
    float way = 0;                         ///< From its start, negative behind it [m]
    bool  road = false;                    ///< There is road below
    Side  left, right;
};

/**
 * Walks along a road through the ground field and looks to both sides at every metre.
 * The direction follows the edges themselves, so bends and roads without lane lines work.
 */
class RoadWalk {
public:
    /// From `start` for at most `length` metres; `bend` is what is known about the curvature [1/m].
    /// `before`: places on the road that lead to the start, where we drove ourselves.
    void go(const GroundField& field, const std::vector<Place>& before, const Place& start, float length, float bend,
            const std::vector<Cover>& covers, const Place& car, float lens);
    const std::vector<Section>& sections() const { return sections_; }
    /// The way after which the road ends in front of us, or what was seen of it.
    float way() const { return way_; }
    bool  ends() const { return ends_; }

private:
    Side look(const Place& at, int side) const;

    const GroundField* field_ = nullptr;
    const std::vector<Cover>* covers_ = nullptr;
    Place car_;
    float lens_ = 1.25f;
    std::vector<Section> sections_;
    float way_ = 0;
    bool  ends_ = false;
};

/// A road that joins ours, in map coordinates.
struct Mouth {
    double u = 0, v = 0;                   ///< Middle of it at the edge of our road
    float  h = 0, width = 0;
    float  depth = 0;                      ///< Seen this far [m]
    float  confidence = 0;
};

/// Side roads along a walk; marks the places in it where the edge is open. `ways`: cross-sections of each.
std::vector<Mouth> findMouths(const GroundField& field, std::vector<Section>& road, bool ends, const std::vector<Cover>& covers,
                              const Place& car, float lens, std::vector<std::vector<Section>>& ways);

} // namespace world
} // namespace miles

#endif
