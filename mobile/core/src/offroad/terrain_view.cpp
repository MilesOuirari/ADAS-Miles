/// @file terrain_view.cpp  The part of the map ahead of the car as a small picture for the screen.
#include "miles/terrain.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

/// Farther ahead than this the slope is not told: on one of two drives it was wrong by 10 degrees there, nearer by 2 to 4 [m].
constexpr double kSlopeUntil = 15;

/// Slope of the plane over 2.5 m around a cell [m/m]; NaN = too little of it is known. Measured on two drives: over 1.25 m, as in
/// TerrainCell, the error is larger than most slopes of a track.
float wideSlope(const TerrainSheet& sheet, const TerrainCell& middle) {
    constexpr int kReach = 5, kLeast = 60;         // 11 x 11 cells
    const int at = static_cast<int>(&middle - sheet.cells.data()), column = at % sheet.columns, row = at / sheet.columns;
    const uint8_t driven = middle.flags & TerrainCell::DRIVEN;                     // see shapeCells(): never mixed
    int n = 0;
    float sx = 0, sy = 0, sz = 0, sxx = 0, sxy = 0, syy = 0, sxz = 0, syz = 0;
    for (int dy = std::max(-kReach, -row); dy <= std::min(kReach, sheet.rows - 1 - row); ++dy)
        for (int dx = std::max(-kReach, -column); dx <= std::min(kReach, sheet.columns - 1 - column); ++dx) {
            const TerrainCell& o = *(&middle + dy * sheet.columns + dx);
            if (!(o.flags & TerrainCell::SEEN) || (o.flags & TerrainCell::DRIVEN) != driven) continue;
            const float x = static_cast<float>(dx), y = static_cast<float>(dy), z = o.up - middle.up;
            ++n;
            sx += x; sy += y; sz += z; sxx += x * x; sxy += x * y; syy += y * y; sxz += x * z; syz += y * z;
        }
    if (n < kLeast) return NAN;
    const float m = 1 / static_cast<float>(n);
    const float xx = sxx - sx * sx * m, xy = sxy - sx * sy * m, yy = syy - sy * sy * m, xz = sxz - sx * sz * m, yz = syz - sy * sz * m;
    const float det = xx * yy - xy * xy;           // 60 cells of 121 never lie on one line
    return std::hypot((xz * yy - yz * xy) / det, (yz * xx - xz * xy) / det) / sheet.cell;
}

} // namespace

TerrainView terrainAhead(const TerrainSheet& sheet, const SlamPose& pose, float ahead, float wide) {
    TerrainView out;
    if (!(ahead > 0 && wide > 0 && ahead <= 200 && wide <= 200)) return out;
    constexpr int kInner = 2;                      // looks into a cell of the picture, along each edge: one per cell of the map
    constexpr int kKinds = static_cast<int>(GroundKind::SKY);
    constexpr float kDegrees = 57.29578f;
    out.columns = static_cast<int>(std::lround(wide / out.cell));
    out.rows = static_cast<int>(std::lround(ahead / out.cell));
    const size_t cells = static_cast<size_t>(out.columns) * static_cast<size_t>(out.rows);
    out.kind.assign(cells, static_cast<uint8_t>(GroundKind::UNKNOWN));
    out.steep.assign(cells, 255);
    out.hidden.assign(cells, 0);
    if (sheet.piece != pose.piece || sheet.resized != pose.resized) return out;        // another ground plan
    const double heading = static_cast<double>(levelHeading(pose)), c = std::cos(heading), s = std::sin(heading);
    size_t i = 0;
    for (int row = 0; row < out.rows; ++row) for (int column = 0; column < out.columns; ++column, ++i) {
        float votes[kKinds] = {}, slope = 0;
        int slopes = 0, hidden = 0, seen = 0;
        for (int k = 0; k < kInner * kInner; ++k) {
            const double x = (row + (k / kInner + 0.5) / kInner) * static_cast<double>(out.cell);
            const double y = (column + (k % kInner + 0.5) / kInner - 0.5 * out.columns) * static_cast<double>(out.cell);
            const TerrainCell* cell = sheet.at(pose.place[0] + x * c - y * s, pose.place[1] + x * s + y * c);
            if (!cell) continue;
            if (cell->kind < kKinds) votes[cell->kind] += static_cast<float>(cell->sure);
            if (cell->flags & TerrainCell::HIDDEN) ++hidden;
            if (!(cell->flags & TerrainCell::SEEN)) continue;
            ++seen;
            const float steep = std::hypot(x, y) < kSlopeUntil || (cell->flags & TerrainCell::DRIVEN) ? wideSlope(sheet, *cell) : NAN;
            if (std::isfinite(steep)) { slope += steep; ++slopes; }
        }
        int best = 0;
        for (int k = 1; k < kKinds; ++k) if (votes[k] >= votes[best]) best = k;        // the same: the worse one
        if (votes[best] > 0) out.kind[i] = static_cast<uint8_t>(best);
        if (slopes > 0) out.steep[i] = static_cast<uint8_t>(std::lround(std::atan(slope / static_cast<float>(slopes)) * kDegrees));
        out.hidden[i] = hidden > seen;
    }
    return out;
}

} // namespace miles
