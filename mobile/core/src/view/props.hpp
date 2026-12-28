#ifndef MILES_VIEW_PROPS_HPP
#define MILES_VIEW_PROPS_HPP

/**
 * @file props.hpp
 * @brief Shapes of the things beside the road.
 *
 * They are quiet symbols of a kind and not copies of real ones, so each is a small mesh that takes the
 * measured size. A corner is given by shares of width, height, depth and lower edge plus a part in metres
 * that keeps its size: a mast grows longer and not thicker.
 *
 * Own axes: x along the wall or the face, y up, z away from the side that looks at the road or at us.
 */

#include "math.hpp"

#include <cstdint>
#include <vector>

namespace miles::view {

/// What the shaders do with a surface. Mirrored in street_shaders.hpp.
enum class Part : uint8_t { WALL, ROOF, BARRIER, CROWN, TRUNK, MAST, LUMINAIRE, PLATE, HOUSING, FACE };

struct PropVertex {
    float share[4];                ///< Of width, height, depth, lower edge
    float metres[3];
    float part;
    float normal[3];
    float open;                    ///< Share of open sky, 0..1
};

enum class PropId : uint8_t { BUILDING, BARRIER, TREE, POLE, LAMP, SIGN, LIGHT, COUNT };
constexpr int kPropCount = static_cast<int>(PropId::COUNT);

struct PropMesh {
    std::vector<PropVertex> vertices;
    std::vector<uint16_t>   indices;
};

/// Half size of the face of a traffic light before it is enlarged [m].
constexpr float kFaceWidth = 0.25f, kFaceHeight = 0.60f;

PropMesh propMesh(PropId id);

} // namespace miles::view

#endif // MILES_VIEW_PROPS_HPP
