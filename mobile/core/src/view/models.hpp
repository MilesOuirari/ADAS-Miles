#ifndef MILES_VIEW_MODELS_HPP
#define MILES_VIEW_MODELS_HPP

/**
 * @file models.hpp
 * @brief The 3D models of the view and the file they are stored in.
 *
 * view/models.bin is written by tools/view/build_models.cpp. Models look along
 * x and stand with their centre above the origin. They are made of rigid parts
 * (bones) so that wheels turn and legs walk without one draw call per part.
 */

#include "math.hpp"
#include <cstdint>
#include <vector>

namespace miles::view {

enum class ModelId : uint8_t { OWN, CAR, VAN, TRUCK, BUS, MOTORCYCLE, BICYCLE, PERSON, COUNT };
constexpr int kModelCount = static_cast<int>(ModelId::COUNT);

/// What the shader does with a surface. Mirrored in shaders.hpp.
enum class Material : uint8_t {
    MATTE,     ///< Colour as it is
    PAINT,     ///< Takes the colour of the instance, with clear coat
    GLASS,
    METAL,
    HEAD,      ///< Head lamp
    TAIL,      ///< Rear lamp, brightens when braking
    SOFT       ///< Clothing and skin, tinted by the instance
};

enum class Joint : uint8_t { BODY, WHEEL, STEERED_WHEEL, THIGH, SHIN, ARM, FOREARM, CRANK };

struct Bone {
    V3      pivot;
    float   radius = 0;            ///< Of a wheel, or length of a crank
    Joint   joint  = Joint::BODY;
    uint8_t parent = 0;
    int8_t  side   = 0;            ///< -1 left, +1 right
    uint8_t unused = 0;
};
constexpr int kMaxBones = 12;
/// A cyclist's ankle, seen from the pedal below it [m].
constexpr V3 kPedalToAnkle{-0.045f, 0.085f, 0.0f};

/// As stored in the file and in the vertex buffer.
struct Vertex {
    int16_t  pos[3];               ///< In units of kPositionUnit
    uint8_t  bone;
    uint8_t  material;
    uint32_t normal;               ///< GL_INT_2_10_10_10_REV
    uint8_t  color[3];             ///< sRGB
    uint8_t  ao;                   ///< Share of open sky above the surface, 0..255
};
static_assert(sizeof(Vertex) == 16, "Vertex is read straight from the file");
constexpr float kPositionUnit = 1.0f / 4000.0f;   ///< [m]

struct Lod {
    std::vector<Vertex>   vertices;
    std::vector<uint16_t> indices;
};

/// Darkness of the ground around a standing model, row 0 = rear, column 0 = left.
constexpr int   kShadowWidth = 64, kShadowLength = 128;
constexpr float kShadowMargin = 1.7f;             ///< Beyond the model on every side [m]

struct Model {
    V3                   size{4.5f, 1.5f, 1.85f}; ///< Length, height, width
    std::vector<Bone>    bones;                   ///< [0] is the body
    Lod                  lods[2];                 ///< Near and far
    std::vector<uint8_t> shadow;                  ///< kShadowWidth * kShadowLength
};

struct ModelFile { Model models[kModelCount]; };

/// Checks every size and index: a damaged file is refused, never read beyond its end.
bool readModels(const std::vector<uint8_t>& data, ModelFile& out);
std::vector<uint8_t> writeModels(const ModelFile& file);

} // namespace miles::view

#endif // MILES_VIEW_MODELS_HPP
