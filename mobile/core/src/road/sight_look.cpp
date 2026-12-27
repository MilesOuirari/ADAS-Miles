#include "sight_look.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numeric>

namespace miles::sight {
namespace {

/// Brightness of every grid point: four pixels spread over its area, which
/// halves the noise and costs the same for every picture size.
void reduce(const Image& image, const Look& l, uint8_t* grid) {
    const size_t w = static_cast<size_t>(image.width()), step = static_cast<size_t>(l.step), half = step / 2;
    for (size_t y = 0; y < static_cast<size_t>(l.rows); ++y) {
        const uint8_t* a = image.gray.data() + y * step * w;
        const uint8_t* b = a + half * w;
        for (size_t x = 0; x < static_cast<size_t>(l.cols); ++x) {
            const size_t i = x * step;
            *grid++ = static_cast<uint8_t>((a[i] + a[i + half] + b[i] + b[i + half] + 2) >> 2);
        }
    }
}

/// A step of `d` from a to b is an edge only if it is not part of a long ramp,
/// as a dirty or wet lens makes it. `before` and `after` are the next points on both sides.
bool isSharp(int d, int before, int after) { return 9 * d >= 4 * std::abs(after - before); }

} // namespace

bool Looker::look(const Image& image, Look& out) {
    const int w = image.width(), h = image.height();
    if (w < 64 || h < 64 || image.gray.size() < static_cast<size_t>(w) * static_cast<size_t>(h)) return false;
    out.step = (std::max(w, h) + kGrid - 1) / kGrid;
    const int cols = out.cols = w / out.step, rows = out.rows = h / out.step;
    if (cols < 2 * kCols || rows < 2 * kRows) return false;
    reduce(image, out, grid_.data());

    const int least = std::max(5, static_cast<int>(std::lround(5 * noise_)));       // About four sigma
    std::array<float, kCells> steps;
    for (int r = 0; r < kRows; ++r) {
        const int y0 = r * rows / kRows, y1 = (r + 1) * rows / kRows;
        for (int c = 0; c < kCols; ++c) {
            const int x0 = c * cols / kCols, x1 = (c + 1) * cols / kCols;
            int sum = 0, edges = 0, sharp = 0, faint = 0, burnt = 0, total = 0;
            for (int y = y0; y < y1; ++y) {
                const uint8_t* p = grid_.data() + y * cols;
                const uint8_t* q = y + 1 < rows ? p + cols : p;
                const uint8_t* over = y > 0 ? p - cols : p;
                const uint8_t* under = y + 2 < rows ? q + cols : q;
                for (int x = x0; x < x1; ++x) {
                    const int v = p[x], across = std::abs(v - p[std::min(x + 1, cols - 1)]), down = std::abs(v - q[x]);
                    const int d = std::max(across, down);
                    sum += v;
                    total += across;
                    if (d >= least && 25 * d > v + 24) {
                        ++faint;
                        if (8 * d > v + 24) {
                            ++edges;
                            sharp += across >= down ? isSharp(d, p[std::max(x - 1, 0)], p[std::min(x + 2, cols - 1)]) : isSharp(d, over[x], under[x]);
                        }
                    }
                    burnt += v >= 250;
                }
            }
            const float n = static_cast<float>((x1 - x0) * (y1 - y0));
            const size_t i = static_cast<size_t>(r * kCols + c);
            out.cells[i] = {static_cast<float>(sum) / n, static_cast<float>(edges) / n, static_cast<float>(sharp) / n,
                            static_cast<float>(faint) / n, static_cast<float>(burnt) / n};
            steps[i] = static_cast<float>(total) / n;
        }
    }
    for (int y = 0; y < rows; ++y) {
        const uint8_t* p = grid_.data() + y * cols;
        const int from = cols / 4, to = cols * 3 / 4;
        out.lines[static_cast<size_t>(y)] = static_cast<float>(std::accumulate(p + from, p + to, 0)) / static_cast<float>(to - from);
    }
    // Even in a city some cells show nothing but sky, road or bonnet.
    std::nth_element(steps.begin(), steps.begin() + kCells / 20, steps.end());
    noise_ += 0.2f * (std::min(steps[kCells / 20], 8.0f) - noise_);
    return true;
}

float shift(const Look& before, const Look& now) {
    const float *a = before.lines.data(), *b = now.lines.data();
    const int count = now.rows, reach = std::min(now.rows, now.cols) / 5;
    // Compares slopes, so that a change of exposure does not look like movement.
    const auto cost = [&](int by) {
        float sum = 0;
        for (int i = reach + 1; i < count - reach - 1; ++i) sum += std::fabs((b[i + by + 1] - b[i + by - 1]) - (a[i + 1] - a[i - 1]));
        return sum;
    };
    int   best = 0;
    float least = std::numeric_limits<float>::max();
    for (int by = -reach; by <= reach; ++by)
        if (const float c = cost(by); c < least) { least = c; best = by; }
    // Lane marks that run towards the camera change the picture but do not move it as a whole.
    if (least > 0.6f * cost(0)) return 0;
    if (std::abs(best) == reach) return static_cast<float>(best);
    const float less = cost(best - 1), more = cost(best + 1), bend = less + more - 2 * least;
    return static_cast<float>(best) + (bend > 1e-6f ? 0.5f * (less - more) / bend : 0);
}

} // namespace miles::sight
