#ifndef MILES_OFFROAD_TERRAIN_GRID_HPP
#define MILES_OFFROAD_TERRAIN_GRID_HPP

/// @file terrain_grid.hpp
/// @brief What TerrainMap keeps per cell, and what one look says about the cells. Inside of the terrain files only.

#include "terrain_fit.hpp"
#include <array>
#include <cmath>
#include <vector>

namespace miles::offroad {

constexpr float kCell = 0.25f;                     ///< [m]
constexpr int   kSide = 240;                       ///< Cells along each edge: 60 m
constexpr int   kKinds = static_cast<int>(GroundKind::SKY);        ///< Kinds that lie on the ground
constexpr int   kBands = 3;                        ///< 4-8, 8-15 and 15-25 m ahead
constexpr float kFarthestGround = 25;              ///< Beyond this the heights are worth nothing [m]

/// 0..2, or -1 outside of all bands. `distance`: on the ground plan [m].
inline int bandOf(float distance) { return distance < 4 || distance >= 25 ? -1 : distance < 8 ? 0 : distance < 15 ? 1 : 2; }

inline V3 operator+(const V3& a, const V3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(const V3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }

/// Lens and axes of a camera in the level axes.
struct Eye {
    V3 lens, right, down, ahead;                   ///< Of the picture, unit vectors
    explicit Eye(const SlamView& view);
};

/// What the map knows about one cell.
struct Cell {
    float up = 0, var = kInf;                      ///< Height [m] and its variance at the time of the last change
    float way = 0;                                 ///< Driven when it was last changed [m]
    float rough = 0;                               ///< Felt while driving over it [m]
    std::array<float, kBands> first{{NAN, NAN, NAN}};              ///< Height the map had when the cell was first seen in each band [m]
    std::array<uint8_t, kKinds> kind{};            ///< Evidence, kLook = one good look
    uint8_t looks = 0, flags = 0;
};

/// The cells around the car. It rolls: a cell keeps its place in memory, and what falls out behind makes room ahead.
class Grid {
public:
    Grid() : cells_(static_cast<size_t>(kSide * kSide)) {}
    void clear() { cells_.assign(cells_.size(), Cell{}); laid_ = false; }
    /// Brings the middle below a place in the level axes.
    void follow(double x, double y);
    int  x0() const { return x0_; }                ///< Whole cells from the origin of the level axes to the first column,
    int  y0() const { return y0_; }                ///< and to the first row
    bool inside(int x, int y) const { return laid_ && x >= x0_ && y >= y0_ && x < x0_ + kSide && y < y0_ + kSide; }
    Cell& at(int x, int y) { return cells_[index(x, y)]; }
    const Cell& at(int x, int y) const { return cells_[index(x, y)]; }
    static int whole(double metres) { return static_cast<int>(std::floor(metres / static_cast<double>(kCell))); }
private:
    static size_t index(int x, int y) {
        const auto round = [](int v) { const int m = v % kSide; return static_cast<size_t>(m < 0 ? m + kSide : m); };
        return round(y) * static_cast<size_t>(kSide) + round(x);
    }
    std::vector<Cell> cells_;
    int  x0_ = 0, y0_ = 0;
    bool laid_ = false;
};

/// What one look says about one cell. However many pixels fell into it, they are one vote: they are wrong together.
struct Vote {
    int   x = 0, y = 0;                            ///< Whole cells from the origin of the level axes
    float up = 0;                                  ///< [m]
    float distance = 0;                            ///< From the lens on the ground plan [m]
    bool  seen = false, hidden = false;            ///< Height means something; or: lies behind an edge
    std::array<float, kKinds> kind{};              ///< Probabilities, all 0 = nothing known
};

/// Turns one look into votes. Keeps its memory from look to look.
class Votes {
public:
    /// Heights and kinds from fitted depth. The cells lie in the square of kSide cells that begins at (x0, y0).
    const std::vector<Vote>& read(const GroundLook& look, const FittedDepth& depth, const SlamView& view, int x0, int y0);
    /// Heights from the points alone: a plane through those ahead, bent to each of them. Only near points.
    const std::vector<Vote>& read(const SlamView& view, int x0, int y0);

private:
    struct Sum { float up = 0, low = kInf, count = 0, all = 0; };
    Vote* vote(double x, double y);
    void  begin(int x0, int y0);
    void  height(double x, double y, float up);
    void  finish();

    int x0_ = 0, y0_ = 0;
    V3  lens_;
    std::vector<uint16_t> place_;                  ///< Per cell of the square: place in votes_ + 1, 0 = none
    std::vector<Vote>     votes_;
    std::vector<Sum>      sums_;                   ///< Beside votes_
};

/// Probability vector of a kind that the network gives with `sure` (0..255).
void addKind(uint8_t kind, uint8_t sure, std::array<float, kKinds>& to);

/// Slope, step and roughness of the cells in columns c0..c1 and rows r0..r1 (without the last ones) from their heights.
void shapeCells(TerrainSheet& sheet, int c0, int c1, int r0, int r1);

} // namespace miles::offroad

#endif
