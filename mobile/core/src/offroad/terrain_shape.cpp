/// @file terrain_shape.cpp  Slope, steps and roughness from the heights of the cells.
#include "terrain_grid.hpp"
#include <algorithm>

namespace miles::offroad {

void shapeCells(TerrainSheet& sheet, int c0, int c1, int r0, int r1) {
    constexpr int kReach = 2;                      // 5 x 5 cells = 1.25 m
    constexpr int kLeast = 12;
    c0 = std::max(c0, 0); r0 = std::max(r0, 0);
    c1 = std::min(c1, sheet.columns); r1 = std::min(r1, sheet.rows);
    struct Near { int dx, dy; float up; };
    std::array<Near, 25> near;
    for (int r = r0; r < r1; ++r) for (int c = c0; c < c1; ++c) {
        TerrainCell& cell = sheet.cells[static_cast<size_t>(r) * static_cast<size_t>(sheet.columns) + static_cast<size_t>(c)];
        cell.slope = cell.step = NAN;              // not known is not flat
        if (!(cell.flags & TerrainCell::DRIVEN)) cell.rough = NAN;                 // there it was felt
        if (!(cell.flags & TerrainCell::SEEN)) continue;
        // Places where the wheels were are exact, the others may be too high or low all together: between both there would be a step
        // that does not exist. So each is compared with its own kind.
        const uint8_t driven = cell.flags & TerrainCell::DRIVEN;
        int n = 0;
        float sx = 0, sy = 0, sz = 0, sxx = 0, sxy = 0, syy = 0, sxz = 0, syz = 0;
        for (int dy = std::max(-kReach, -r); dy <= std::min(kReach, sheet.rows - 1 - r); ++dy)
            for (int dx = std::max(-kReach, -c); dx <= std::min(kReach, sheet.columns - 1 - c); ++dx) {
                const TerrainCell& o = *(&cell + dy * sheet.columns + dx);
                if (!(o.flags & TerrainCell::SEEN) || (o.flags & TerrainCell::DRIVEN) != driven) continue;
                const float x = static_cast<float>(dx), y = static_cast<float>(dy), z = o.up - cell.up;
                near[static_cast<size_t>(n++)] = {dx, dy, z};
                sx += x; sy += y; sz += z; sxx += x * x; sxy += x * y; syy += y * y; sxz += x * z; syz += y * z;
            }
        if (n < kLeast) continue;
        const float m = 1 / static_cast<float>(n);
        const float xx = sxx - sx * sx * m, xy = sxy - sx * sy * m, yy = syy - sy * sy * m, xz = sxz - sx * sz * m, yz = syz - sy * sz * m;
        const float det = xx * yy - xy * xy;       // at least 12 of 25 cells never lie on one line
        const float a = (xz * yy - yz * xy) / det, b = (yz * xx - xz * xy) / det, middle = (sz - a * sx - b * sy) * m;
        float rest = 0, step = 0;
        for (int i = 0; i < n; ++i) {
            const Near& o = near[static_cast<size_t>(i)];
            const float beyond = o.up - a * static_cast<float>(o.dx) - b * static_cast<float>(o.dy);
            rest += (beyond - middle) * (beyond - middle);
            if (std::abs(o.dx) <= 1 && std::abs(o.dy) <= 1) step = std::max(step, std::fabs(beyond));
        }
        cell.slope = std::hypot(a, b) / sheet.cell;
        cell.step = step;
        if (!driven) cell.rough = std::sqrt(rest * m);
    }
}

} // namespace miles::offroad
