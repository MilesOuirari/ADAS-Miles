#include "ground.hpp"

#include <cstddef>

namespace miles::view {
namespace {

constexpr float kStep = 0.05f;            ///< Between two changes of the texture [s]
constexpr float kAgain = 0.25f;           ///< Between two calculations while only lines and edges move [s]

struct Axes { V2 u, v; };
Axes axes(float heading) {
    const float c = std::cos(heading), s = std::sin(heading);
    return {{c, s}, {-s, c}};
}
float distance(V2 p, V2 a, V2 b, float& along, float& side) {
    const V2 d = b - a, q = p - a;
    const float n = std::max(dot(d, d), 1e-6f);
    along = dot(q, d) / n;
    side = (d.x * q.y - d.y * q.x) / std::sqrt(n);            // positive = to the right of a -> b
    return length2(q - clamp(along, 0.0f, 1.0f) * d);
}
bool usable(const GroundMap& m) {
    const auto number = [](float v) { return std::isfinite(v) && std::fabs(v) < 1e4f; };
    return m.rows > 0 && m.columns > 0 && m.rows <= GroundField::kMaxSide && m.columns <= GroundField::kMaxSide &&
           m.cell >= 0.05f && m.cell <= 2.0f && number(m.x) && number(m.y) && number(m.heading) &&
           m.surface.size() == static_cast<size_t>(m.rows) * static_cast<size_t>(m.columns) && m.sure.size() == m.surface.size();
}

/// Weighted mean of five neighbours in both directions. `line` keeps one row.
void smooth(std::vector<float>& f, int rows, int columns, std::vector<float>& line) {
    const size_t w = static_cast<size_t>(columns), h = static_cast<size_t>(rows);
    const auto five = [](float a, float b, float c, float d, float e) { return 0.0625f * (a + e) + 0.25f * (b + d) + 0.375f * c; };
    line.assign(w + 4, 0.0f);
    for (size_t r = 0; r < h; ++r) {
        float* row = &f[r * w];
        std::copy(row, row + w, line.begin() + 2);
        const float* in = line.data();
        for (size_t c = 0; c < w; ++c) row[c] = five(in[c], in[c + 1], in[c + 2], in[c + 3], in[c + 4]);
    }
    // Down the columns with the last two rows kept, so that no second field is needed.
    line.assign(3 * w, 0.0f);
    float *two = line.data(), *one = two + w, *now = one + w;
    for (size_t r = 0; r < h; ++r) {
        float* row = &f[r * w];
        std::copy(row, row + w, now);
        const float* next = r + 1 < h ? row + w : nullptr;
        const float* after = r + 2 < h ? row + 2 * w : nullptr;
        for (size_t c = 0; c < w; ++c) row[c] = five(two[c], one[c], now[c], next ? next[c] : 0.0f, after ? after[c] : 0.0f);
        float* free = two;
        two = one; one = now; now = free;
    }
}

/// Mean of a square of 2 * `reach` + 1 cells, in one pass each way. Beyond the field counts as 0.
void spread(std::vector<float>& f, int rows, int columns, int reach, std::vector<float>& line) {
    const float part = 1.0f / static_cast<float>(2 * reach + 1);
    const auto pass = [&](size_t first, size_t step, int n) {
        line.assign(static_cast<size_t>(n + 2 * reach + 1), 0.0f);
        for (int i = 0; i < n; ++i) line[static_cast<size_t>(i + reach)] = f[first + static_cast<size_t>(i) * step];
        float sum = 0;
        for (int i = 0; i < 2 * reach; ++i) sum += line[static_cast<size_t>(i)];
        for (int i = 0; i < n; ++i) {
            sum += line[static_cast<size_t>(i + 2 * reach)];
            f[first + static_cast<size_t>(i) * step] = part * sum;
            sum -= line[static_cast<size_t>(i)];
        }
    };
    for (int r = 0; r < rows; ++r) pass(static_cast<size_t>(r) * static_cast<size_t>(columns), 1, columns);
    for (int c = 0; c < columns; ++c) pass(static_cast<size_t>(c), static_cast<size_t>(columns), rows);
}

/// One step of every byte towards its goal; never stops before it is reached. True when nothing is left to do.
bool closer(std::vector<uint8_t>& now, const std::vector<uint8_t>& to, int share) {
    int left = 0;
    for (size_t i = 0; i < now.size(); ++i) {
        const int d = to[i] - now[i];
        const int next = now[i] + ((d * share + (d > 0 ? 255 : 0)) >> 8);
        now[i] = static_cast<uint8_t>(next);
        left |= to[i] - next;
    }
    return left == 0;
}

uint8_t byte(float v) { return static_cast<uint8_t>(clamp(255.0f * v + 0.5f, 0.0f, 255.0f)); }

} // namespace

void GroundField::update(const GroundMap* map, Motion since, Motion ahead, const EdgeLine* const edges[2], const std::vector<RoadArm>& arms, float dt, bool snap) {
    corner_ = passed(corner_, since.way, since.turn);
    heading_ -= since.turn;
    since_look_ += dt;
    since_step_ += dt;

    if (map && usable(*map)) {
        const V2 corner = passed({map->x, map->y}, ahead.way, ahead.turn);
        const float heading = map->heading - ahead.turn;
        const bool fresh = !known_ || version_ != map->version || rows_ != map->rows || columns_ != map->columns || cell_ != map->cell;
        if (fresh) moveCells(corner, heading, map->rows, map->columns, map->cell);
        const float k = snap || !visible_ ? 1.0f : approach(dt, 0.25f);
        corner_ = corner_ + k * (corner - corner_);
        heading_ += k * std::remainder(heading - heading_, 2.0f * kPi);
        if (fresh || since_look_ > kAgain) {
            compute(*map, corner_, heading_, edges, arms);
            version_ = map->version;
            since_look_ = 0;
            settled_ = false;
        }
        known_ = true;
    } else if (known_) {
        std::fill(shares_to_.begin(), shares_to_.end(), uint8_t{0});
        known_ = false;
        settled_ = false;
    }

    if (settled_ || !(snap || since_step_ > kStep)) return;
    if (snap) {
        shares_ = shares_to_;
        settled_ = true;
    } else {
        // Without a map only the visibility goes; the shapes stay what they were.
        const int share = std::max(1, static_cast<int>(256.0f * approach(since_step_, kFade)));
        if (!known_) for (size_t i = 0; i < shares_.size(); ++i) if (i % 4 != 3) shares_to_[i] = shares_[i];
        settled_ = closer(shares_, shares_to_, share);
    }
    since_step_ = 0;
    ++revision_;
    visible_ = known_ || !settled_;
}

/// The cells keep their place on the road when the map moves on by some rows or gets a new direction.
void GroundField::moveCells(V2 corner, float heading, int rows, int columns, float cell) {
    const size_t count = static_cast<size_t>(rows) * static_cast<size_t>(columns);
    std::vector<uint8_t> shares(4 * count, 0);
    if (visible_ && !shares_.empty()) {
        const Axes to = axes(heading), from = axes(heading_);
        const float turned = std::remainder(heading - heading_, 2.0f * kPi);
        const bool same = std::fabs(turned) < 0.05f && cell == cell_;
        const V2 off = corner_ - corner;
        // Whole cells while the direction stays: the shapes are not blurred by moving them again and again.
        const int down = static_cast<int>(std::lround(dot(off, to.u) / cell)), right = static_cast<int>(std::lround(dot(off, to.v) / cell));
        for (int r = 0; r < rows; ++r) for (int c = 0; c < columns; ++c) {
            int r0 = r - down, c0 = c - right;
            if (!same) {
                const V2 p = corner + ((static_cast<float>(r) + 0.5f) * cell) * to.u + ((static_cast<float>(c) + 0.5f) * cell) * to.v - corner_;
                r0 = static_cast<int>(std::floor(dot(p, from.u) / cell_));
                c0 = static_cast<int>(std::floor(dot(p, from.v) / cell_));
            }
            if (r0 < 0 || c0 < 0 || r0 >= rows_ || c0 >= columns_) continue;
            const size_t i = static_cast<size_t>(r) * static_cast<size_t>(columns) + static_cast<size_t>(c);
            const size_t j = static_cast<size_t>(r0) * static_cast<size_t>(columns_) + static_cast<size_t>(c0);
            for (size_t k = 0; k < 4; ++k) shares[4 * i + k] = shares_[4 * j + k];
        }
        if (same) corner_ = corner_ - (static_cast<float>(down) * cell) * from.u - (static_cast<float>(right) * cell) * from.v;
        else { corner_ = corner; heading_ = heading; }
    } else {
        corner_ = corner;
        heading_ = heading;
    }
    shares_ = std::move(shares);
    shares_to_.assign(4 * count, 0);
    rows_ = rows;
    columns_ = columns;
    cell_ = cell;
}

void GroundField::compute(const GroundMap& map, V2 corner, float heading, const EdgeLine* const edges[2], const std::vector<RoadArm>& arms) {
    const size_t count = map.surface.size();
    const Axes a = axes(heading);
    const auto place = [&](int r, int c) {
        return corner + ((static_cast<float>(r) + 0.5f) * cell_) * a.u + ((static_cast<float>(c) + 0.5f) * cell_) * a.v;
    };
    const auto index = [this](int r, int c) { return static_cast<size_t>(r) * static_cast<size_t>(columns_) + static_cast<size_t>(c); };
    /// Calls f(row, column, place) for all cells near a line from p to q.
    const auto around = [&](V2 p, V2 q, float reach, const auto& f) {
        const float ru0 = dot(p - corner, a.u), ru1 = dot(q - corner, a.u), rv0 = dot(p - corner, a.v), rv1 = dot(q - corner, a.v);
        const auto first = [&](float x, float y) { return std::max(0, static_cast<int>(std::floor((std::min(x, y) - reach) / cell_))); };
        const auto last = [&](float x, float y, int n) { return std::min(n - 1, static_cast<int>(std::floor((std::max(x, y) + reach) / cell_))); };
        const int r1 = last(ru0, ru1, rows_), c1 = last(rv0, rv1, columns_);
        for (int r = first(ru0, ru1); r <= r1; ++r) for (int c = first(rv0, rv1); c <= c1; ++c) f(r, c, place(r, c));
    };

    std::vector<float> &road = work_[0], &drive = work_[1], &paved = work_[2], &seen = work_[3];
    for (std::vector<float>& w : work_) w.assign(count, 0.0f);
    looked_.assign(count, 0.0f);
    // One cell of pavement between road and grass is the kerb stone, which the edge shows already.
    const auto kerbStone = [&](size_t i) {
        const int r = static_cast<int>(i) / columns_, c = static_cast<int>(i) % columns_;
        if (r < 1 || c < 1 || r > rows_ - 2 || c > columns_ - 2) return false;
        const auto at = [&](int dr, int dc) { return static_cast<Surface>(map.surface[index(r + dr, c + dc)]); };
        const auto between = [&](int dr, int dc) {
            const Surface one = at(dr, dc), other = at(-dr, -dc);
            const auto grass = [](Surface s) { return s == Surface::GREEN || s == Surface::TREE; };
            const auto lane = [](Surface s) { return s == Surface::ROAD || s == Surface::MARKING; };
            return (lane(one) && grass(other)) || (lane(other) && grass(one));
        };
        return between(1, 0) || between(0, 1) || between(1, 1) || between(1, -1);
    };
    for (size_t i = 0; i < count; ++i) {
        float is_road = 0, is_paved = 0;
        // Also where a house stands somebody has looked; only the really unknown makes the ground fade.
        looked_[i] = static_cast<Surface>(map.surface[i]) < Surface::OTHER && map.sure[i] > 0 ? 1.0f : 0.0f;
        switch (static_cast<Surface>(map.surface[i])) {
            case Surface::ROAD: case Surface::MARKING: case Surface::CROSSING: is_road = is_paved = 1; break;
            case Surface::SIDEWALK: is_paved = kerbStone(i) ? 0.0f : 1.0f; break;
            case Surface::GREEN: case Surface::TREE: break;
            // What stands on the ground says nothing about it. PARKING neither: the networks cannot tell car parks from
            // roads and pavements, so what is called one stays empty.
            default: continue;
        }
        const float w = static_cast<float>(map.sure[i]) / 255.0f;
        road[i] = drive[i] = w * is_road;
        paved[i] = w * is_paved;
        seen[i] = w;
    }
    // The beginning of a side road: decides where the map says little or nothing itself.
    for (const RoadArm& arm : arms) {
        const bool ok = std::isfinite(arm.x + arm.y + arm.heading) && arm.width > 1.5f && arm.width < 30.0f && arm.confidence > 0.25f;
        if (!ok) continue;
        constexpr float kReach = 11.0f;
        const V2 from{arm.x, arm.y}, along{std::cos(arm.heading), std::sin(arm.heading)};
        around(from, from + kReach * along, 0.5f * arm.width, [&](int r, int c, V2 p) {
            const float x = dot(p - from, along), y = std::fabs(along.x * (p.y - from.y) - along.y * (p.x - from.x));
            const size_t i = index(r, c);
            const float w = 0.8f * std::min(arm.confidence, 1.0f) * (1.0f - smoothstep(0.35f * kReach, kReach, x));
            if (x < -1.0f || y > 0.5f * arm.width) return;
            for (std::vector<float>& f : work_) f[i] += w;
            looked_[i] = 1;
        });
    }
    // The bonnet hides the first metres, and what the map says about the place below us is old. We stand on a road, so
    // where road is seen straight ahead it reaches up to us.
    const auto cellAt = [&](V2 p) {
        const int r = static_cast<int>(std::floor(dot(p - corner, a.u) / cell_)), c = static_cast<int>(std::floor(dot(p - corner, a.v) / cell_));
        return r < 0 || c < 0 || r >= rows_ || c >= columns_ ? count : index(r, c);
    };
    for (float x = 2.0f; x < 12.0f; x += 0.5f * cell_) {
        const size_t first = cellAt({x, 0});
        if (first == count || seen[first] < 0.3f) continue;
        if (road[first] > 0.9f * seen[first]) around({-5, 0}, {x, 0}, 1.6f, [&](int r, int c, V2 p) {
            const size_t i = index(r, c);
            if (p.x < -5 || p.x > x || std::fabs(p.y) > 1.6f) return;
            const float sure = std::max(seen[i], seen[first]);
            for (std::vector<float>& f : work_) f[i] = sure;
            looked_[i] = 1;
        });
        break;
    }
    // Twice: outlines made from pictures waver by a cell or two, kerbs do not.
    for (std::vector<float>& w : work_) for (int k = 0; k < 2; ++k) smooth(w, rows_, columns_, line_);
    spread(looked_, rows_, columns_, 4, line_);
    for (size_t i = 0; i < count; ++i) {
        const float n = seen[i] > 0.004f ? 1.0f / seen[i] : 0.0f;
        road[i] *= n;
        drive[i] *= n;
        paved[i] *= n;
    }

    // A measured edge is smoother and more exact than the cells: the road ends there.
    // Cells behind it that still say road are then the ground that follows, not a strip of pavement nobody saw.
    constexpr float kReach = 1.6f;
    for (int side = 0; side < 2; ++side) {
        if (!edges[side] || edges[side]->points.size() < 2) continue;
        const std::vector<EdgeLine::Point>& p = edges[side]->points;
        const float inner = side == 0 ? 1.0f : -1.0f;          // the road lies to the right of the left edge
        near_.assign(count, kReach);
        share_.resize(count);
        much_.assign(count, 0.0f);
        beyond_drive_.resize(count);
        beyond_paved_.resize(count);
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            const V2 way = p[i + 1].at - p[i].at;
            const float outward = -inner * kReach / std::max(length2(way), 1e-3f);
            const V2 further{-outward * way.y, outward * way.x};
            const float from = edges[side]->weight(i), to = edges[side]->weight(i + 1);
            around(p[i].at, p[i + 1].at, kReach, [&](int r, int c, V2 at) {
                float t = 0, across = 0;
                const float d = distance(at, p[i].at, p[i + 1].at, t, across);
                const size_t k = index(r, c);
                if (d >= near_[k] || t < -0.3f || t > 1.3f) return;
                near_[k] = d;
                share_[k] = clamp(0.5f + inner * across * slope(), 0.0f, 1.0f);
                much_[k] = mix(from, to, clamp(t, 0.0f, 1.0f)) * (1.0f - smoothstep(0.9f, kReach, d));
                const size_t b = cellAt(at + further);
                const float open = b == count || seen[b] <= 0.004f ? 0.0f : 1.0f - road[b];
                beyond_drive_[k] = open > 0.3f ? (drive[b] - road[b]) / open : 1.0f;     // road goes on there as well: left as it is
                beyond_paved_[k] = open > 0.3f ? (paved[b] - road[b]) / open : 1.0f;
            });
        }
        for (size_t k = 0; k < count; ++k) {
            if (much_[k] <= 0) continue;
            const float now = mix(road[k], share_[k], much_[k]), lost = std::max(road[k] - now, 0.0f);
            road[k]  = now;
            drive[k] = std::max(drive[k] - lost * (1.0f - beyond_drive_[k]), now);
            paved[k] = std::max(paved[k] - lost * (1.0f - beyond_paved_[k]), now);
        }
    }
    for (size_t i = 0; i < count; ++i) {
        shares_to_[4 * i]     = byte(road[i]);
        shares_to_[4 * i + 1] = byte(drive[i]);
        shares_to_[4 * i + 2] = byte(paved[i]);
        shares_to_[4 * i + 3] = byte(seen[i] * smoothstep(0.35f, 0.95f, looked_[i]));
    }
}

float GroundField::roadAt(V2 p) const {
    if (!visible_ || shares_.empty()) return 0;
    const Axes a = axes(heading_);
    const int r = static_cast<int>(std::floor(dot(p - corner_, a.u) / cell_)), c = static_cast<int>(std::floor(dot(p - corner_, a.v) / cell_));
    if (r < 0 || c < 0 || r >= rows_ || c >= columns_) return 0;
    const size_t i = 4 * (static_cast<size_t>(r) * static_cast<size_t>(columns_) + static_cast<size_t>(c));
    return static_cast<float>(shares_[i]) * static_cast<float>(shares_[i + 3]) / 65025.0f;
}

std::vector<PaintedPlace> GroundField::painted(const GroundMap& map) {
    std::vector<PaintedPlace> found;
    if (!usable(map)) return found;
    std::vector<char> done(map.surface.size(), 0);
    std::vector<int> open;
    std::vector<V2> cells;
    std::vector<float> along, across;
    for (size_t start = 0; start < done.size(); ++start) {
        const Surface kind = static_cast<Surface>(map.surface[start]);
        const auto wanted = [&](size_t i) { return !done[i] && static_cast<Surface>(map.surface[i]) == kind && map.sure[i] > 60; };
        if ((kind != Surface::CROSSING && kind != Surface::MARKING) || !wanted(start)) continue;
        const bool crossing = kind == Surface::CROSSING;
        // A gap of one cell does not split a crossing.
        const int reach = crossing ? 2 : 1;
        open.assign(1, static_cast<int>(start));
        done[start] = 1;
        cells.clear();
        float sure = 0;
        while (!open.empty()) {
            const int i = open.back(), r = i / map.columns, c = i % map.columns;
            open.pop_back();
            cells.push_back({(static_cast<float>(r) + 0.5f) * map.cell, (static_cast<float>(c) + 0.5f) * map.cell});
            sure += static_cast<float>(map.sure[static_cast<size_t>(i)]) / 255.0f;
            const int r_last = std::min(r + reach, map.rows - 1), c_last = std::min(c + reach, map.columns - 1);
            for (int r1 = std::max(r - reach, 0); r1 <= r_last; ++r1) for (int c1 = std::max(c - reach, 0); c1 <= c_last; ++c1) {
                const size_t j = static_cast<size_t>(r1) * static_cast<size_t>(map.columns) + static_cast<size_t>(c1);
                if (wanted(j)) { done[j] = 1; open.push_back(static_cast<int>(j)); }
            }
        }
        const float n = static_cast<float>(cells.size()), area = n * map.cell * map.cell;
        if (area < (crossing ? 4.0f : 0.6f)) continue;
        V2 mean;
        for (const V2 p : cells) mean = mean + (1.0f / n) * p;
        float uu = 0, uv = 0, vv = 0;
        for (const V2 p : cells) { const V2 d = p - mean; uu += d.x * d.x; uv += d.x * d.y; vv += d.y * d.y; }
        const float turn = 0.5f * std::atan2(2.0f * uv, uu - vv), cs = std::cos(turn), sn = std::sin(turn);
        along.clear();
        across.clear();
        for (const V2 p : cells) { along.push_back(cs * (p.x - mean.x) + sn * (p.y - mean.y)); across.push_back(cs * (p.y - mean.y) - sn * (p.x - mean.x)); }
        // Two cells of a hundred at each end may be wrong without moving it.
        const auto range = [&](std::vector<float>& v) {
            const size_t skip = v.size() / 50;
            std::sort(v.begin(), v.end());
            return V2{v[skip] - 0.5f * map.cell, v[v.size() - 1 - skip] + 0.5f * map.cell};
        };
        const V2 l = range(along), w = range(across);
        PaintedPlace k;
        k.crossing = crossing;
        k.half_length = 0.5f * (l.y - l.x);
        k.half_width = 0.5f * (w.y - w.x);
        // What does not fill its rectangle is a wrong label or a mixture of several.
        if (area < 4.0f * k.half_length * k.half_width * (crossing ? 0.55f : 0.45f)) continue;
        if (crossing) {
            if (k.half_width < 0.7f || k.half_length < 1.2f || k.half_length > 16.0f || k.half_width > 6.0f) continue;
        } else {
            if (k.half_length < 0.7f || k.half_width > 0.8f || k.half_length < 1.8f * k.half_width) continue;
            k.half_width = clamp(0.28f * area / (2.0f * k.half_length), 0.07f, 0.25f);      // paint is thinner than the cells it touches
        }
        const float ml = 0.5f * (l.x + l.y), mw = 0.5f * (w.x + w.y);
        k.at = {mean.x + ml * cs - mw * sn, mean.y + ml * sn + mw * cs};
        k.heading = turn;
        k.sure = sure / n;
        found.push_back(k);
    }
    return found;
}

} // namespace miles::view
