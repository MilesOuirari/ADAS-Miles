#ifndef MILES_VIEW_GROUND_HPP
#define MILES_VIEW_GROUND_HPP

/**
 * @file ground.hpp
 * @brief The map of the ground, prepared for the shader. No OpenGL here.
 *
 * Cells of 0.4 m drawn as they are would show steps. The field holds smooth shares instead: the border
 * of the road is where its share crosses one half, a clean line at any size. The shares are counted
 * among the cells that were seen, so a road that runs into the unknown does not end there: it fades
 * out over a few metres.
 * New looks replace old ones gradually.
 */

#include "math.hpp"
#include "miles/surroundings.hpp"

#include <vector>

namespace miles::view {

/// Where a point that stands still is after the car has driven `way` metres and turned by `turn`.
inline V2 passed(V2 p, float way, float turn) {
    const V2 d = p - V2{way * std::cos(0.5f * turn), way * std::sin(0.5f * turn)};
    const float c = std::cos(turn), s = std::sin(turn);
    return {c * d.x + s * d.y, c * d.y - s * d.x};
}

/// Edge of the road as a line of points; `shown` 0..1 at each of them, 0 across the mouth of a side road.
struct EdgeLine {
    struct Point { V2 at; float shown = 0; };
    std::vector<Point> points;
    /// How much the line counts at a point. Near the mouth of a side road the kerb turns away from it: there the cells know the shape better.
    float weight(size_t i) const {
        float least = 1;
        for (size_t k = i > 2 ? i - 3 : 0; k < std::min(i + 4, points.size()); ++k)
            least = std::min(least, points[k].shown + 0.28f * std::fabs(static_cast<float>(k) - static_cast<float>(i)));
        return least;
    }
};

/// Zebra crossing or painted bar: one group of cells that fills a rectangle.
struct PaintedPlace {
    bool  crossing = false;
    V2    at;
    float heading = 0;             ///< Of its long side, on a crossing the way people walk [rad]
    float half_length = 0, half_width = 0;
    float sure = 0;                ///< 0..1
};

class GroundField {
public:
    static constexpr int   kMaxSide = 320;        ///< Larger maps are refused
    static constexpr float kFade = 0.35f;         ///< Time constant of a change [s]

    /// `turn`, `way`: own movement since the last call. `ahead`: way and turn from the time of the map to now.
    struct Motion { float way = 0, turn = 0; };
    /// `map` may be null: everything fades away. `edges`: left and right.
    void update(const GroundMap* map, Motion since, Motion ahead, const EdgeLine* const edges[2], const std::vector<RoadArm>& arms, float dt, bool snap);
    void clear() { *this = GroundField{}; }

    bool  empty() const { return !visible_; }
    int   rows() const { return rows_; }
    int   columns() const { return columns_; }
    float cell() const { return cell_; }
    V2    corner() const { return corner_; }
    float heading() const { return heading_; }
    uint32_t revision() const { return revision_; }          ///< Changes when the cells below do
    const std::vector<uint8_t>& shares() const { return shares_; }   ///< Road, drivable, paved, seen; row by row
    /// Share of road at a place of the vehicle frame, 0..1; 0 where nothing was seen.
    float roadAt(V2 p) const;

    /// Zebra crossings and painted bars of a map, in metres and directions of the field: x along its rows, y along its columns.
    static std::vector<PaintedPlace> painted(const GroundMap& map);

    /// How fast the share of road changes across a straight border [1/m].
    float slope() const { return 0.28f / cell_; }

private:
    void moveCells(V2 corner, float heading, int rows, int columns, float cell);
    void compute(const GroundMap& map, V2 corner, float heading, const EdgeLine* const edges[2], const std::vector<RoadArm>& arms);

    int      rows_ = 0, columns_ = 0;
    float    cell_ = 0.4f;
    V2       corner_;
    float    heading_ = 0;
    uint32_t version_ = 0, revision_ = 0;
    bool     known_ = false, visible_ = false, settled_ = true;
    float    since_look_ = 0, since_step_ = 0;
    std::vector<uint8_t> shares_, shares_to_;
    std::vector<float>   work_[4], line_, near_, share_, much_, looked_, beyond_drive_, beyond_paved_;
};

} // namespace miles::view

#endif // MILES_VIEW_GROUND_HPP
