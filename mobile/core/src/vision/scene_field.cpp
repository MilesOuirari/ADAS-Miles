#include "scene_field.hpp"
#include <algorithm>
#include <cmath>

namespace miles::scene {

void read(const float* raw, int rows, int columns, SceneLook& out) {
    out.columns = 2 * columns;
    out.rows = 2 * rows;
    const size_t cells = static_cast<size_t>(out.columns) * static_cast<size_t>(out.rows);
    out.surface.assign(cells, static_cast<uint8_t>(Surface::OTHER));
    out.score.assign(cells, 0);
    for (int row = 0; row < rows; ++row) for (int column = 0; column < columns; ++column) for (int quarter = 0; quarter < 4; ++quarter, raw += kSurfaces) {
        int best = 0;
        for (int k = 1; k < kSurfaces; ++k) if (raw[k] > raw[best]) best = k;
        float sum = 0;
        for (int k = 0; k < kSurfaces; ++k) sum += std::exp(raw[k] - raw[best]);
        if (!std::isfinite(sum) || sum < 1) continue;                      // damaged numbers: not known
        const size_t i = static_cast<size_t>(2 * row + quarter / 2) * static_cast<size_t>(out.columns) + static_cast<size_t>(2 * column + quarter % 2);
        out.surface[i] = static_cast<uint8_t>(best);
        out.score[i] = static_cast<uint8_t>(std::lround(255.0f / sum));
    }
}

void readRange(const float* raw, float step, SceneLook& out) {
    constexpr float kFocal = 562.0f;
    out.range.assign(out.surface.size(), 0.0f);
    for (int row = 0; row < out.rows / 2; ++row) for (int column = 0; column < out.columns / 2; ++column) for (int quarter = 0; quarter < 4; ++quarter, ++raw) {
        const size_t i = static_cast<size_t>(2 * row + quarter / 2) * static_cast<size_t>(out.columns) + static_cast<size_t>(2 * column + quarter % 2);
        const bool sky = out.surface[i] == static_cast<uint8_t>(Surface::SKY);
        if (!sky && *raw > -2 && *raw < 8) out.range[i] = std::exp(*raw) / (kFocal * step);
    }
}

void blank(SceneLook& look, const Box& picture) {
    if (look.columns < 1 || look.rows < 1) return;
    const float w = look.area.width() / static_cast<float>(look.columns), h = look.area.height() / static_cast<float>(look.rows);
    for (int row = 0; row < look.rows; ++row) {
        const float v = look.area.y0 + (static_cast<float>(row) + 0.5f) * h;
        for (int column = 0; column < look.columns; ++column) {
            const float u = look.area.x0 + (static_cast<float>(column) + 0.5f) * w;
            if (u >= picture.x0 && u <= picture.x1 && v >= picture.y0 && v <= picture.y1) continue;
            const size_t i = static_cast<size_t>(row) * static_cast<size_t>(look.columns) + static_cast<size_t>(column);
            look.surface[i] = static_cast<uint8_t>(Surface::OTHER);
            look.score[i] = 0;
            if (!look.range.empty()) look.range[i] = 0;
        }
    }
}

} // namespace miles::scene
