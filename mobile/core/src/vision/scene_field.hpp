#ifndef MILES_VISION_SCENE_FIELD_HPP
#define MILES_VISION_SCENE_FIELD_HPP

#include "miles/surroundings.hpp"

/// From the raw numbers of the scene network to a field of surfaces.
namespace miles::scene {

constexpr int kStep = 8;                   ///< Pixels of the input per cell of the output
constexpr int kSurfaces = static_cast<int>(Surface::COUNT);
constexpr int kNumbers = 4 * kSurfaces;    ///< Per cell: upper left quarter, upper right, lower left, lower right

/// Most likely surface and its probability for every quarter of a cell. Sets everything but `area` and `lights`.
void read(const float* raw, int rows, int columns, SceneLook& out);

/// The distance of every quarter. `raw`: ln(metres straight ahead * 562 / focal length in pixels of the input), four
/// numbers per cell; `step`: picture pixels per pixel of the input. For all cells of the field that read() has made.
void readRange(const float* raw, float step, SceneLook& out);

/// Cells whose middle lies outside of `picture` show padding: OTHER with probability 0.
void blank(SceneLook& look, const Box& picture);

} // namespace miles::scene

#endif
