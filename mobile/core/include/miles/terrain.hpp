#ifndef MILES_TERRAIN_HPP
#define MILES_TERRAIN_HPP

/**
 * @file terrain.hpp
 * @brief The ground ahead without roads: height, slope, steps and what it consists of.
 *
 * (Not called "ground map": that name belongs to the flat map of the street in surroundings.hpp.)
 *
 * One network looks at a picture and tells relative depth and the kind of ground. The points of SLAM give the depth its size, the
 * pose gives it its place. Cells lie in the level axes of slam.hpp.
 *
 * Rules that everybody who uses the map has to keep:
 *  - A cell that was never seen is unknown, not flat and not free.
 *  - A ditch is mostly not seen. What is hidden behind an edge is marked HIDDEN.
 *  - The map helps to see and to learn. It is no permission to drive.
 */

#include "miles/slam.hpp"
#include "miles/types.hpp"
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace miles {

/// Order = channels of the output "ground" of the network, see models/ground.
enum class GroundKind : uint8_t {
    EASY,            ///< Track, road, firm ground
    SLOW,            ///< Can be crossed slowly: grass, snow, leaves
    SOFT,            ///< Danger of getting stuck: soft sand, water
    PLANTS,          ///< Bushes, high grass, ground not to drive on
    HARD,            ///< Rocks, trunks, fences, vehicles, people
    SKY,
    COUNT,
    UNKNOWN = 255
};

/// Everything the ground network says about one picture.
struct GroundLook {
    Time t = 0;
    Box  area;                                      ///< Part of the upright picture it covers [px]
    int  depth_columns = 0, depth_rows = 0;
    std::vector<float> depth;                       ///< Row by row, bigger = nearer; size and zero are NOT known
    int  kind_columns = 0, kind_rows = 0;
    std::vector<uint8_t> kind;                      ///< GroundKind
    std::vector<uint8_t> sure;                      ///< Probability of it, 0..255
};

/// Runs the ground network. Not thread-safe: use one instance per thread.
class GroundReader {
public:
    GroundReader();
    ~GroundReader();
    bool load(const std::string& model_path, int threads);      ///< Takes the sizes of input and outputs from the file
    bool loaded() const;
    float milliseconds() const;                     ///< Typical time of one pass, 0 before the first one
    /// Part of a picture that fits the shape of the input: full width, its middle on the height `horizon` [px] plus a fifth of its
    /// own height, moved into the picture. For a picture that is not wide enough: full height.
    Box  area(const Intrinsics& cam, float horizon) const;
    bool run(const Image& image, const Box& area, GroundLook& out);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct TerrainCell {
    enum Flag : uint8_t {
        SEEN   = 1,                                 ///< The height means something
        HIDDEN = 2,                                 ///< Lies behind an edge that the camera cannot look over: perhaps a ditch
        DRIVEN = 4                                  ///< Our own wheels were here: the best height there is
    };
    float   up    = 0;                              ///< Height above the origin of the level axes, positive UP [m]
    float   sigma = kInf;                           ///< Of it [m]. Believe TerrainSheet::off more: on ground it was not tuned on, this was 2.3 times too small
    float   slope = 0;                              ///< Of the plane over 1.25 m, steepest direction [m/m]. NaN = not known, as for the next two
    float   step  = 0;                              ///< Largest difference to a neighbour beyond that slope [m]
    float   rough = 0;                              ///< What is left over from that plane; where we drove: felt by the sensors [m]
    uint8_t kind  = static_cast<uint8_t>(GroundKind::UNKNOWN);
    uint8_t sure  = 0;                              ///< Of the kind, 0..255
    uint8_t looks = 0;                              ///< Looks that saw it, at most 255
    uint8_t flags = 0;
};

/// The map at one moment. Never changed once it is published.
struct TerrainSheet {
    Time     t = 0;
    uint32_t piece = 0, resized = 0;                ///< Of the poses it was made with
    float    cell = 0.25f;                          ///< Edge [m]
    int      columns = 0, rows = 0;                 ///< Columns along x, rows along y of the level axes
    double   x = 0, y = 0;                          ///< Level axes: corner of cell (0, 0) with the smallest x and y [m]
    std::vector<TerrainCell> cells;                 ///< Row by row
    /// How far the map was off where the wheels came later: the height a cell had when it was first seen 4-8, 8-15, 15-25 m ahead. 68 % [m].
    /// Infinite = not tested yet.
    std::array<float, 3> off{{kInf, kInf, kInf}};
    uint32_t version = 0;

    /// Cell that holds a place in the level axes, null outside the map.
    const TerrainCell* at(double px, double py) const {
        const double c = std::floor((px - x) / static_cast<double>(cell)), r = std::floor((py - y) / static_cast<double>(cell));
        if (!(c >= 0 && r >= 0 && c < columns && r < rows)) return nullptr;
        return &cells[static_cast<size_t>(r) * static_cast<size_t>(columns) + static_cast<size_t>(c)];
    }
};

/// Collects looks from many places. Not for several threads at once, except sheet().
class TerrainMap {
public:
    TerrainMap();
    ~TerrainMap();
    /// `view`: what SLAM knows about the same picture. False: too few points to give the depth its size, or they contradict it;
    /// then only the kind of ground is entered, for cells whose height is known.
    bool add(const GroundLook& look, const SlamView& view);
    /// Without the network: heights from the points alone, coarse and up to about 8 m.
    void add(const SlamView& view);
    /// The wheels are at this place now. `shaking`: spread of the vertical acceleration [m/s²].
    void drove(const SlamPose& pose, float lens_height, float shaking);
    /// Forgets everything by itself when `piece` or `resized` of the poses change.
    void clear();
    std::shared_ptr<const TerrainSheet> sheet() const;          ///< Null before the first look

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// The part ahead of the car as a small picture that turns with the car, for the screen.
struct TerrainView {
    float cell = 0.5f;                              ///< [m]
    int   columns = 0, rows = 0;                    ///< Left to right; near to far, the first row at the lens
    std::vector<uint8_t> kind;                      ///< GroundKind, UNKNOWN = never seen
    std::vector<uint8_t> steep;                     ///< Slope over 2.5 m in degrees, 255 = not known, always so beyond 15 m
    std::vector<uint8_t> hidden;                    ///< 1 = behind an edge
};
TerrainView terrainAhead(const TerrainSheet& sheet, const SlamPose& pose, float ahead = 25, float wide = 20);

} // namespace miles

#endif
