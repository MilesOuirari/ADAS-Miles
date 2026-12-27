#ifndef MILES_ROAD_SIGHT_LOOK_HPP
#define MILES_ROAD_SIGHT_LOOK_HPP

/**
 * @file sight_look.hpp
 * @brief What SightCheck measures in one picture.
 *
 * The picture is reduced to a grid of about 320 points along its longer side,
 * whatever its size, so that cost and meaning stay the same. An edge counts by
 * its contrast relative to the brightness around it, as the eye sees it: fog,
 * spray and glare lower exactly that, while a dark but clear night keeps it.
 */

#include "miles/types.hpp"
#include <array>

namespace miles::sight {

constexpr int kCols = 16, kRows = 12, kCells = kCols * kRows;
constexpr int kGrid = 320;                      ///< Most points along one side

struct Cell {
    float mean  = 0;                            ///< Brightness 0..255
    float edges = 0;                            ///< Share of points with a clear edge
    float sharp = 0;                            ///< The same without the blurred ones
    float faint = 0;                            ///< Share of points with an edge that is just more than noise
    float burnt = 0;                            ///< Share of points at the upper end of the scale
};

struct Look {
    std::array<Cell, kCells>  cells{};
    int                       cols = 0, rows = 0;   ///< Points across and down
    int                       step = 1;             ///< Pixels from point to point
    std::array<float, kGrid>  lines{};              ///< Mean brightness of every line, middle of the picture

    const Cell& at(int col, int row) const { return cells[static_cast<size_t>(row * kCols + col)]; }
};

class Looker {
public:
    /// False if the picture is too small or incomplete.
    bool look(const Image& image, Look& out);

private:
    std::array<uint8_t, kGrid * kGrid> grid_{};
    float noise_ = 0;                           ///< Mean step between points where nothing is drawn, from earlier pictures
};

/// How far `now` moved down against `before`, in points; 0 if movement does not explain the difference.
float shift(const Look& before, const Look& now);

} // namespace miles::sight

#endif
