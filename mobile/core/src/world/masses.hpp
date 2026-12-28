#ifndef MILES_WORLD_MASSES_HPP
#define MILES_WORLD_MASSES_HPP

#include "road_shape.hpp"
#include <vector>

namespace miles {
namespace world {

/// Enters the foot of buildings, fences and trees into the field: the line where they stand on the ground.
void enterFeet(GroundField& field, const Place& car, const SightPlane& sight, const SceneLook& look);

/// Buildings, walls, fences, guard rails and trees along the road.
class Masses {
public:
    void reset() { *this = Masses(); }
    /// Finds them in the field along the given walks and joins them with what was known. `news`: how much
    /// this look can tell what the last one did not, 0..1.
    void find(const GroundField& field, const std::vector<const std::vector<Section>*>& roads, const Place& car,
              const SightPlane& sight, const SceneLook& look, float news, uint32_t& next_id);
    void publish(const Place& car, std::vector<Thing>& out) const;

private:
    struct Wall {
        uint32_t id;
        ThingKind kind;
        double u0, v0, u1, v1;             ///< Foot line; the body lies to its right
        float  height, belief;
        float  depth;                      ///< How far its body can reach before there is road again [m]
        bool   guess;                      ///< Its foot was never seen
        bool   met;
    };
    struct Tree {
        uint32_t id;
        double u, v;
        float  height, width, belief;
        float  crown;                      ///< Lower edge of the crown [m]
        bool   met;
    };
    void walls(const GroundField& field, const std::vector<Section>& road, int side, Solid what, std::vector<Wall>& out) const;
    void clear(const GroundField& field);
    void join();                           ///< Makes one wall of pieces that continue or repeat each other
    void trees(const GroundField& field, const Place& car, std::vector<Tree>& out) const;
    void measure(const SightPlane& sight, const SceneLook& look, const Place& car);

    std::vector<Wall> walls_;
    std::vector<Tree> trees_;
};

} // namespace world
} // namespace miles

#endif
