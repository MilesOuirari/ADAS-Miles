#ifndef MILES_VIEW_STREET_HPP
#define MILES_VIEW_STREET_HPP

/**
 * @file street.hpp
 * @brief The surroundings on the display: ground, road edges, marks on the road and standing things.
 *
 * They arrive a few times per second with the time they belong to. Here they stand still on the road
 * while the car drives past, small corrections are closed smoothly, and what is new or no longer seen
 * fades. No OpenGL here.
 */

#include "ground.hpp"
#include "miles/types.hpp"

#include <memory>
#include <vector>

namespace miles::view {

class Scene;

constexpr float kThingFade = 0.6f;            ///< [s]
constexpr float kForgotten = 2.5f;            ///< Older surroundings are not shown any more [s]

/// Something that stands beside the road, as drawn.
struct ShownThing {
    uint32_t  id = 0;                         ///< 0 = no longer reported, fading out
    ThingKind kind = ThingKind::POLE;
    V2    pos;                                ///< Middle of the foot; of a wall: of the side facing the road
    float heading = 0;                        ///< Where a face looks to; a wall runs that way, its house lies to the right [rad]
    float width = 1, depth = 1, height = 3, bottom = 0;
    float alpha = 0;                          ///< 0..1, fades
    float sure = 0;                           ///< 0 pale .. 1 full
    float hidden = 0;                         ///< Behind a building, or a building around the eye, 0..1: set by the drawing
    float lit[3] = {};                        ///< Red, yellow, green lamp, 0..1
    float ours = 0;                           ///< Light for our lane, 0..1
    int   arrow = 0;
    float variety = 0;                        ///< So that not all trees are the same; stays when the number changes [rad]
    bool  seen = false;
};

struct ShownEdge {
    EdgeLine line;
    EdgeKind kind = EdgeKind::UNKNOWN;
};

struct ShownPaint {
    PaintedPlace place;
    float alpha = 0;
    bool  seen = false;
};

class Street {
public:
    /// After Scene::update(): uses its speed, lines and path. `state` may be null.
    void update(const LiveState* state, const Scene& scene, float dt);
    void clear();

    std::vector<ShownThing>&       things()             { return things_; }
    const std::vector<ShownThing>& things() const       { return things_; }
    const std::vector<ShownPaint>& paint() const        { return paint_; }
    const ShownEdge&               edge(int side) const { return edges_[side]; }     ///< 0 left, 1 right
    const GroundField&             ground() const       { return ground_; }
    float hush = 0;                           ///< An alert is on: the surroundings step back, 0..1

private:
    void updateThings(const Surroundings* s, GroundField::Motion ahead, float dt, bool snap);
    void updateEdges(const Surroundings* s, GroundField::Motion ahead, float dt, bool snap);
    void updatePaint(const Surroundings* s, GroundField::Motion ahead, float dt, bool snap);

    std::vector<ShownThing>   things_;
    std::vector<ShownPaint>   paint_;
    std::vector<PaintedPlace> places_;       ///< Of the newest map, in its own axes
    ShownEdge   edges_[2];
    GroundField ground_;
    uint32_t    map_version_ = 0;
    bool        map_known_ = false;
};

} // namespace miles::view

#endif // MILES_VIEW_STREET_HPP
