#ifndef ADAS_RENDER_WORLD_SCENERY_HPP
#define ADAS_RENDER_WORLD_SCENERY_HPP

/**
 * @file Scenery.hpp
 * @brief Terrain and roadside objects, generated per 40 m of road.
 *
 * A cell depends only on its index, the run's seed and the junctions, ramps
 * and crossings that touch it. It is written in road coordinates and baked
 * into one vertex buffer; the vertex shader bends it along the road.
 */

#include "Frame.hpp"
#include "Mood.hpp"

namespace adas::render::world {

// ─── Road layout that scenery has to keep clear of ─────────────────────────

/// Junctions, crossings and ramps seen during this run. Kept a little longer
/// than they are published, so nothing regrows while it is still in view.
struct Layout {
    static constexpr float32 kRampRadius = 232.6f;   ///< The parabola merging traffic drives; mirrored in the ground shader
    static constexpr float32 kRampTaper  = 45.0f;

    std::vector<float32> junctions;   ///< Stop lines
    std::vector<float32> crossings;   ///< Centres
    std::vector<OnRamp>  ramps;

    void clear() { junctions.clear(); crossings.clear(); ramps.clear(); }

    void merge(const RoadFeatures& f, float32 ego_s) {
        const auto add = [](std::vector<float32>& list, float32 s) {
            for (const float32 known : list) if (std::abs(known - s) < 0.5f) return;
            list.push_back(s);
        };
        for (size_t i = 0; i < f.intersection_count; ++i) add(junctions, f.intersections[i].stop_line_s);
        for (size_t i = 0; i < f.crosswalk_count; ++i)    add(crossings, f.crosswalks[i].s);
        for (size_t i = 0; i < f.ramp_count; ++i) {
            boolean known = false;
            for (const auto& r : ramps) known = known || std::abs(r.start_s - f.ramps[i].start_s) < 0.5f;
            if (!known) ramps.push_back(f.ramps[i]);
        }
        const float32 gone = ego_s - 160.0f;
        const auto drop = [](auto& list, auto pred) { list.erase(std::remove_if(list.begin(), list.end(), pred), list.end()); };
        drop(junctions, [&](float32 s) { return s + 20.0f < gone; });
        drop(crossings, [&](float32 s) { return s < gone; });
        drop(ramps, [&](const OnRamp& r) { return r.end_s + kRampTaper < gone; });
    }

    /// Changes whenever a feature inside [s0, s1] appears.
    uint32 signature(float32 s0, float32 s1) const {
        uint32 h = 1;
        const auto mix = [&h](float32 v) { h = hash32(h ^ static_cast<uint32>(static_cast<int>(v * 4.0f))); };
        for (const float32 s : junctions) if (s + 45.0f > s0 && s - 25.0f < s1) mix(s);
        for (const float32 s : crossings) if (s + 20.0f > s0 && s - 20.0f < s1) mix(s + 0.25f);
        for (const auto& r : ramps) {
            if (r.end_s + kRampTaper + 20.0f > s0 && r.start_s - kRampReach < s1) { mix(r.start_s); mix(r.end_s); }
        }
        return h;
    }

    /// Right-hand edge of the paved surface on the right side of the road.
    float32 rightEdge(float32 s, float32 normal) const {
        float32 e = normal;
        for (const auto& r : ramps) {
            if (s >= r.start_s - 45.0f && s <= r.end_s) e = std::max(e, normal + 3.5f);
            else if (s > r.end_s && s < r.end_s + kRampTaper) {
                const float32 t = (s - r.end_s) / kRampTaper;
                e = std::max(e, normal + 3.5f * (1.0f - t * t * (3.0f - 2.0f * t)));
            }
        }
        return e;
    }

    /// 1 where a pavement can run along the road, 0 where a crossing road interrupts it.
    float32 pavement(float32 s) const {
        float32 there = 1.0f;
        for (const float32 j : junctions) {
            const float32 outside = std::max(j + 6.0f - s, s - (j + 20.0f));
            there = std::min(there, std::clamp(outside / 0.4f, 0.0f, 1.0f));
        }
        return there;
    }

    /// Distance from (s, d) to the closest ramp, measured to its centreline.
    float32 rampDistance(float32 s, float32 d) const {
        float32 best = 1e6f;
        for (const auto& r : ramps) {
            const float32 x = r.start_s - s;
            if (x < -(r.end_s - r.start_s) - kRampTaper || x > kRampReach) continue;
            if (x <= 0.0f) { best = std::min(best, std::abs(d - kRampLaneCenter)); continue; }
            const float32 slope = x / kRampRadius;
            const float32 c     = kRampLaneCenter + 0.5f * x * slope;
            best = std::min(best, std::abs(d - c) / std::sqrt(1.0f + slope * slope));
        }
        return best;
    }

    /// True if a circle at (s, d) touches neither the crossing roads nor a ramp.
    boolean isFree(float32 s, float32 d, float32 radius) const {
        for (const float32 j : junctions) if (s > j + 4.5f - radius && s < j + 21.5f + radius) return false;
        return rampDistance(s, d) > 4.2f + radius;
    }
};

// ─── Generator ─────────────────────────────────────────────────────────────

constexpr float32 kCellLength = 40.0f;
constexpr float32 kKerbLine   = 7.32f;    ///< Outer edge of the gutter
constexpr float32 kPavementEnd = 11.8f;

struct SceneryMesh {
    MeshBuilder ground;
    MeshBuilder solid;
};

class SceneryGenerator {
public:
    SceneryGenerator(const Mood& mood, uint32 seed, const Layout& layout)
        : mood_(mood), seed_(seed), layout_(layout) {}

    SceneryMesh build(int cell) const {
        SceneryMesh out;
        const float32 s0 = static_cast<float32>(cell) * kCellLength;
        Random random(hash32(static_cast<uint32>(cell) * 73856093u) ^ seed_);
        ground(out.ground, s0);
        Builder b{ out.solid, random, s0 };
        switch (mood_.setting) {
        case Setting::MOTORWAY:   motorway(b, cell, false); break;
        case Setting::COUNTRY:    motorway(b, cell, true);  break;
        case Setting::EXPRESSWAY: expressway(b, cell);      break;
        case Setting::CITY:
        case Setting::VILLAGE:    town(b, cell);            break;
        }
        return out;
    }

    /// Terrain height at (s, d); 0 on and next to anything drivable.
    float32 height(float32 s, float32 d) const {
        const float32 amplitude = mood_.setting == Setting::MOTORWAY ? 9.0f :
                                  mood_.setting == Setting::COUNTRY  ? 5.0f : 0.0f;
        if (amplitude == 0.0f) return 0.0f;
        const float32 a = std::abs(d);
        float32 mask = smooth(13.0f, 80.0f, a) * (1.0f - smooth(220.0f, 315.0f, a));
        if (mask <= 0.0f) return 0.0f;
        mask *= smooth(6.0f, 60.0f, layout_.rampDistance(s, d));
        const float32 n = 0.68f * valueNoise(s / 170.0f, d / 120.0f, 11u) + 0.32f * valueNoise(s / 62.0f, d / 48.0f, 29u);
        return mask * std::max(amplitude * (1.9f * n - 0.55f), -1.4f);
    }

private:
    struct Builder {
        MeshBuilder& m;
        Random&      random;
        float32      s0;      ///< Absolute s of the cell origin; mesh positions are relative to it
    };

    static float32 smooth(float32 a, float32 b, float32 x) {
        const float32 t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    float32 valueNoise(float32 x, float32 y, uint32 salt) const {
        const float32 fx = std::floor(x), fy = std::floor(y);
        const auto corner = [&](int i, int j) {
            const uint32 kx = static_cast<uint32>(static_cast<int>(fx) + i);
            const uint32 ky = static_cast<uint32>(static_cast<int>(fy) + j);
            return static_cast<float32>(hash32(kx * 374761393u ^ ky * 668265263u ^ (seed_ + salt) * 1274126177u) >> 8) / 16777216.0f;
        };
        const float32 tx = smooth(0.0f, 1.0f, x - fx), ty = smooth(0.0f, 1.0f, y - fy);
        const float32 a = corner(0, 0) + (corner(1, 0) - corner(0, 0)) * tx;
        const float32 b = corner(0, 1) + (corner(1, 1) - corner(0, 1)) * tx;
        return a + (b - a) * ty;
    }

    // ─── Terrain ───────────────────────────────────────────────────────
    void ground(MeshBuilder& m, float32 s0) const {
        constexpr float32 columns[] = { -320, -230, -165, -120, -88, -66, -50, -38, -28, -20, -13, 0,
                                         13, 20, 28, 38, 50, 66, 88, 120, 165, 230, 320 };
        constexpr int n_cols = static_cast<int>(sizeof(columns) / sizeof(columns[0]));
        constexpr int n_rows = 8;
        for (int r = 0; r <= n_rows; ++r) {
            const float32 x = kCellLength * static_cast<float32>(r) / static_cast<float32>(n_rows);
            for (const float32 d : columns) {
                const float32 s  = s0 + x;
                const float32 dx = height(s + 2.0f, d) - height(s - 2.0f, d);
                const float32 dz = height(s, d + 2.0f) - height(s, d - 2.0f);
                m.vertex({ x, height(s, d), d }, glm::normalize(glm::vec3(-dx, 4.0f, -dz)));
            }
        }
        for (int r = 0; r < n_rows; ++r) {
            for (int c = 0; c + 1 < n_cols; ++c) {
                const uint32 i = static_cast<uint32>(r * n_cols + c);
                const uint32 j = i + static_cast<uint32>(n_cols);
                m.indices.insert(m.indices.end(), { i, j, i + 1, i + 1, j, j + 1 });
            }
        }
    }

    // ─── Vegetation ────────────────────────────────────────────────────
    Rgb foliage(Random& r, boolean conifer) const {
        constexpr Rgb greens[]  = { rgb(0x5E8C3E), rgb(0x6F9B45), rgb(0x4F7F3C), rgb(0x7FA34B), rgb(0x5A8A50) };
        constexpr Rgb needles[] = { rgb(0x3C6B47), rgb(0x47754A), rgb(0x355F45), rgb(0x4F7D52) };
        constexpr Rgb autumn[]  = { rgb(0xC98B32), rgb(0xB8662E), rgb(0xD1A63F), rgb(0xA9853A) };
        if (conifer) return scaled(needles[r.index(4)], r.range(0.88f, 1.12f));
        if (r.chance(mood_.autumn)) return scaled(autumn[r.index(4)], r.range(0.90f, 1.08f));
        return scaled(greens[r.index(5)], r.range(0.88f, 1.12f));
    }

    void conifer(Builder& b, const glm::vec3& at, float32 h) const {
        MeshBuilder& m = b.m;
        const float32 r = h * b.random.range(0.20f, 0.27f);
        const Rgb leaf = foliage(b.random, true);
        m.noAo().matte(rgb(0x6B4F3A)).cylinder(at, at + glm::vec3(0, 0.22f * h, 0), 0.035f * h, 0.03f * h, 5, false, true);
        for (int k = 0; k < 3; ++k) {
            const float32 t  = static_cast<float32>(k);
            const float32 y0 = at.y + h * (0.14f + 0.24f * t);
            const float32 y1 = at.y + h * (0.52f + 0.24f * t);
            m.ao(0.62f, 1.0f, y0, y1).matte(scaled(leaf, 0.90f + 0.09f * t));
            const float32 rr = r * (1.0f - 0.25f * t);
            m.cylinder({ at.x, y0, at.z }, { at.x + b.random.range(-0.02f, 0.02f) * h, y1, at.z + b.random.range(-0.02f, 0.02f) * h }, rr, 0.0f, 7, true, true);
        }
    }

    void broadleaf(Builder& b, const glm::vec3& at, float32 h) const {
        MeshBuilder& m = b.m;
        Random& r = b.random;
        const Rgb leaf = foliage(r, false);
        const float32 w = h * r.range(0.27f, 0.36f);
        m.noAo().matte(rgb(0x70563F)).cylinder(at, at + glm::vec3(0, 0.45f * h, 0), 0.032f * h, 0.022f * h, 6, false);
        m.ao(0.55f, 1.05f, at.y + 0.25f * h, at.y + 0.95f * h);
        m.matte(leaf).blob(at + glm::vec3(0, 0.62f * h, 0), { w, 0.36f * h, w }, 5, 7, 0.10f, r.next());
        const float32 a = r.range(0.0f, 2.0f * kPi);
        for (int k = 0; k < 2; ++k) {
            const float32 t = a + kPi * static_cast<float32>(k) + r.range(-0.5f, 0.5f);
            const glm::vec3 off(std::cos(t) * w * 0.62f, r.range(0.44f, 0.60f) * h, std::sin(t) * w * 0.62f);
            m.matte(scaled(leaf, r.range(0.92f, 1.08f)));
            m.blob(at + off, glm::vec3(w * 0.66f, 0.23f * h, w * 0.66f), 4, 6, 0.10f, r.next());
        }
    }

    void poplar(Builder& b, const glm::vec3& at, float32 h) const {
        MeshBuilder& m = b.m;
        m.noAo().matte(rgb(0x70563F)).cylinder(at, at + glm::vec3(0, 0.2f * h, 0), 0.02f * h, 0.018f * h, 5, false);
        m.ao(0.60f, 1.05f, at.y, at.y + h).matte(foliage(b.random, false));
        m.blob(at + glm::vec3(0, 0.56f * h, 0), { 0.13f * h, 0.44f * h, 0.13f * h }, 6, 6, 0.08f, b.random.next());
    }

    void bush(Builder& b, const glm::vec3& at, float32 r) const {
        b.m.ao(0.55f, 1.0f, at.y, at.y + r).matte(scaled(foliage(b.random, false), 0.94f));
        b.m.blob(at + glm::vec3(0, 0.42f * r, 0), { r * b.random.range(0.9f, 1.3f), 0.72f * r, r }, 4, 6, 0.12f, b.random.next());
    }

    void tree(Builder& b, const glm::vec3& at, float32 h) const {
        const float32 pick = b.random.unit();
        if (pick < 0.34f)      conifer(b, at, h * 1.15f);
        else if (pick < 0.90f) broadleaf(b, at, h);
        else                   poplar(b, at, h * 1.35f);
    }

    void grassTuft(Builder& b, const glm::vec3& at, float32 h, const Rgb& c) const {
        b.m.ao(0.7f, 1.1f, at.y, at.y + h).matte(c);
        for (int k = 0; k < 3; ++k) {
            const float32 a = b.random.range(0.0f, 2.0f * kPi);
            const glm::vec3 side(std::cos(a) * 0.09f, 0.0f, std::sin(a) * 0.09f);
            const glm::vec3 tip = at + glm::vec3(b.random.range(-0.14f, 0.14f), h * b.random.range(0.7f, 1.0f), b.random.range(-0.14f, 0.14f));
            const uint32 i = b.m.vertex(at - side, { 0, 1, 0 });
            b.m.vertex(at + side, { 0, 1, 0 });
            b.m.vertex(tip, { 0, 1, 0 });
            b.m.indices.insert(b.m.indices.end(), { i, i + 1, i + 2 });
        }
    }

    // ─── Motorway and country road ─────────────────────────────────────
    void motorway(Builder& b, int cell, boolean country) const {
        Random& r = b.random;
        for (const float32 side : { -1.0f, 1.0f }) {
            if (!country) guardRail(b, side);
            delineators(b, cell, side, country);

            const Rgb dry = mixed(rgb(0x6E8F45), rgb(0xB8A860), 0.25f + mood_.autumn);
            for (int k = 0; k < 34; ++k) {
                const float32 x = r.range(0.0f, kCellLength), d = side * r.range(country ? 9.2f : 9.6f, 17.0f);
                const float32 h = r.range(0.22f, 0.50f);
                const Rgb     c = scaled(dry, r.range(0.80f, 1.15f));
                if (layout_.isFree(b.s0 + x, d, 0.3f)) grassTuft(b, { x, height(b.s0 + x, d), d }, h, c);
            }

            if (country) avenue(b, side);
            for (int k = 0; k < 26; ++k) {
                const float32 x = r.range(0.0f, kCellLength);
                const float32 u = r.unit();
                const float32 a = 16.5f + 150.0f * u * u;
                const float32 h = r.range(6.0f, 11.0f);
                const uint32  keep = r.next();
                // Low-frequency density: woods here, open views there.
                const float32 wood = valueNoise((b.s0 + x) / 95.0f, side * (3.0f + a / 85.0f), 51u);
                const float32 near_road = 1.0f - smooth(18.0f, 40.0f, a);
                if (wood < 0.52f + 0.10f * near_road) continue;
                const float32 d = side * a;
                if (!layout_.isFree(b.s0 + x, d, 3.0f)) continue;
                Random own(keep);
                Builder t{ b.m, own, b.s0 };
                tree(t, { x, height(b.s0 + x, d) - 0.1f, d }, h);
            }
            for (int k = 0; k < 9; ++k) {
                const float32 x = r.range(0.0f, kCellLength), d = side * r.range(12.5f, 34.0f), size = r.range(0.6f, 1.5f);
                const uint32 keep = r.next();
                if (valueNoise((b.s0 + x) / 40.0f, side * 7.0f + d / 30.0f, 77u) < 0.50f || !layout_.isFree(b.s0 + x, d, 1.5f)) continue;
                Random own(keep);
                Builder t{ b.m, own, b.s0 };
                bush(t, { x, height(b.s0 + x, d), d }, size);
            }
            hedge(b, side);
            if (r.chance(country ? 0.20f : 0.07f)) {
                const float32 x = r.range(12.0f, 28.0f), d = side * r.range(country ? 34.0f : 62.0f, 105.0f);
                if (layout_.isFree(b.s0 + x, d, 14.0f)) farm(b, { x, height(b.s0 + x, d) - 0.2f, d });
            }
        }
        rampWood(b);
        if (!country && hash32(static_cast<uint32>(cell) ^ seed_ * 31u) % 23u == 7u && cell > 4) bridge(b);
    }

    /// Trees between a ramp and the carriageway, and around the place where the ramp leaves the view.
    void rampWood(Builder& b) const {
        for (const auto& r : layout_.ramps) {
            for (int k = 0; k < 56; ++k) {
                Random own(hash32(static_cast<uint32>(static_cast<int>(r.start_s)) * 7919u + static_cast<uint32>(k)) ^ seed_);
                const float32 back   = own.range(74.0f, kRampReach + 22.0f);
                const float32 x      = r.start_s - back - b.s0;
                const float32 centre = kRampLaneCenter + 0.5f * back * back / Layout::kRampRadius;
                const float32 d      = own.chance(0.72f) ? own.range(13.5f, std::max(14.0f, centre - 4.0f)) : centre + own.range(5.0f, 22.0f);
                if (x < 0.0f || x >= kCellLength || !layout_.isFree(b.s0 + x, d, 1.6f)) continue;
                Builder t{ b.m, own, b.s0 };
                const glm::vec3 at(x, height(b.s0 + x, d) - 0.1f, d);
                if (own.chance(0.45f)) bush(t, at, own.range(1.2f, 2.2f));
                else                   tree(t, at, own.range(6.0f, 9.5f));
            }
        }
    }

    /// Double-wave steel barrier on posts, swinging around the acceleration lane.
    void guardRail(Builder& b, float32 side) const {
        constexpr float32 step = 4.0f;
        const auto line = [&](float32 x) { return side > 0.0f ? layout_.rightEdge(b.s0 + x, 8.75f) : 8.75f; };
        for (float32 x = 0.0f; x < kCellLength - 0.1f; x += step) {
            // Where a ramp joins from the right the rail would run across it.
            boolean open = false;
            if (side > 0.0f) {
                for (const auto& r : layout_.ramps) open = open || (b.s0 + x + step > r.start_s - 52.0f && b.s0 + x < r.start_s);
            }
            if (open) continue;
            const float32 z0 = side * line(x), z1 = side * line(x + step);
            b.m.noAo().matte(rgb(0xB9C0C6), 0.55f);
            // Cross-section towards the traffic: two ridges with a valley between them.
            constexpr glm::vec2 profile[] = { { 0.00f, 0.46f }, { 0.07f, 0.54f }, { 0.01f, 0.62f }, { 0.07f, 0.70f }, { 0.00f, 0.78f } };
            for (int k = 0; k < 4; ++k) {
                const glm::vec2 p = profile[k], q = profile[k + 1];
                const glm::vec3 a(x, p.y, z0 - side * p.x), c(x + step, p.y, z1 - side * p.x);
                const glm::vec3 e(x + step, q.y, z1 - side * q.x), f(x, q.y, z0 - side * q.x);
                if (side > 0.0f) b.m.quad(c, a, f, e); else b.m.quad(a, c, e, f);
            }
            b.m.ao(0.6f, 1.0f, 0.0f, 0.5f).matte(rgb(0x8F979D), 0.3f);
            const float32 zp = z0 + side * 0.07f;
            b.m.box({ x - 0.04f, 0.0f, zp - 0.05f }, { x + 0.04f, 0.74f, zp + 0.05f });
        }
    }

    void delineators(Builder& b, int cell, float32 side, boolean country) const {
        // One post every 50 m of road, independent of the cell grid.
        const int first = static_cast<int>(std::ceil(static_cast<float32>(cell) * kCellLength / 50.0f));
        for (int k = first; static_cast<float32>(k) * 50.0f < b.s0 + kCellLength; ++k) {
            const float32 s = static_cast<float32>(k) * 50.0f, x = s - b.s0;
            const float32 d = side * ((side > 0.0f ? layout_.rightEdge(s, 9.3f) : 9.3f) - (country ? 0.6f : 0.0f));
            if (!layout_.isFree(s, d, -0.6f)) continue;
            b.m.ao(0.7f, 1.0f, 0.0f, 0.4f).matte(rgb(0xF2F2EE));
            b.m.box({ x - 0.05f, 0.0f, d - 0.06f }, { x + 0.05f, 1.0f, d + 0.06f });
            b.m.noAo().matte(rgb(0x202224)).box({ x - 0.055f, 0.70f, d - 0.065f }, { x + 0.055f, 0.90f, d + 0.065f });
            b.m.matte(rgb(0xFFC878)).box({ x - 0.065f, 0.75f, d - 0.03f }, { x - 0.054f, 0.86f, d + 0.03f });
        }
    }

    void avenue(Builder& b, float32 side) const {
        for (const float32 x : { 7.0f, 20.0f, 33.0f }) {
            const float32 d = side * 12.2f, h = b.random.range(7.5f, 9.5f);
            const uint32 keep = b.random.next();
            if (b.random.chance(0.12f) || !layout_.isFree(b.s0 + x, d, 2.0f)) continue;
            Random own(keep);
            Builder t{ b.m, own, b.s0 };
            broadleaf(t, { x + side * 1.5f, height(b.s0 + x, d), d }, h);
        }
    }

    /// Field boundary: a run of joined bushes parallel to the road.
    void hedge(Builder& b, float32 side) const {
        if (valueNoise(b.s0 / 160.0f, side * 5.0f, 91u) < 0.55f) return;
        for (float32 x = 2.0f; x < kCellLength; x += 3.4f) {
            const float32 d = side * (44.0f + 1.0f * std::sin(b.s0 + x));
            const float32 size = b.random.range(1.5f, 2.3f);
            if (layout_.isFree(b.s0 + x, d, 2.0f)) bush(b, { x, height(b.s0 + x, d), d }, size);
        }
    }

    void farm(Builder& b, const glm::vec3& at) const {
        house(b, at, 13.0f, 8.5f, 2, rgb(0xE9DFCB), rgb(0xA4553C), at.z > 0.0f ? -1.0f : 1.0f);
        const float32 back = at.z > 0.0f ? 15.0f : -15.0f;
        MeshBuilder& m = b.m;
        const glm::vec3 c = at + glm::vec3(-6.0f, 0.0f, back);
        m.ao(0.7f, 1.0f, c.y, c.y + 3.0f).matte(rgb(0x8E4B3A));
        m.box(c + glm::vec3(-10, 0, -5), c + glm::vec3(10, 4.6f, 5));
        m.noAo().matte(rgb(0x6B6F73));
        gable(m, c + glm::vec3(0, 4.6f, 0), 10.4f, 5.5f, 3.0f, rgb(0x8E4B3A));
    }

    /// Overpass across the motorway with its embankments.
    void bridge(Builder& b) const {
        const float32 x = 0.5f * kCellLength;
        for (const float32 dx : { -16.0f, 0.0f, 16.0f }) {
            if (!layout_.isFree(b.s0 + x + dx, 9.0f, 6.0f) || layout_.rightEdge(b.s0 + x + dx, 0.0f) > 0.5f) return;
        }
        MeshBuilder& m = b.m;
        const Rgb concrete = rgb(0xC3C0B8);
        constexpr float32 reach = 17.0f, half = 4.6f, deck = 6.1f;
        m.noAo().matte(concrete);
        m.box({ x - half, deck, -reach }, { x + half, deck + 0.95f, reach }, true);
        m.matte(scaled(concrete, 1.08f));
        for (const float32 e : { -1.0f, 1.0f }) {
            m.box({ x + e * half - 0.18f, deck + 0.75f, -reach }, { x + e * half + 0.18f, deck + 1.55f, reach }, true);
            m.matte(rgb(0x9AA3A8), 0.4f).box({ x + e * half - 0.04f, deck + 2.0f, -reach }, { x + e * half + 0.04f, deck + 2.1f, reach }, true);
            m.matte(scaled(concrete, 1.08f));
        }
        for (const float32 side : { -1.0f, 1.0f }) {
            for (const float32 px : { -2.6f, 2.6f }) {
                m.ao(0.65f, 1.0f, 0.0f, 2.0f).matte(scaled(concrete, 0.94f));
                m.cylinder({ x + px, 0.0f, side * 10.4f }, { x + px, deck, side * 10.4f }, 0.45f, 0.45f, 10, false);
            }
            // Embankment: a grassy wedge that carries the crossing road out of sight.
            m.noAo().matte(rgb(0x75904C));
            const float32 z0 = side * (reach - 4.5f), z1 = side * reach, z2 = side * 120.0f;
            const float32 top = deck + 0.9f, foot = half + 11.0f;
            const auto q = [&](const glm::vec3& a, const glm::vec3& c, const glm::vec3& e, const glm::vec3& f) {
                if (side > 0.0f) m.quad(a, c, e, f); else m.quad(c, a, f, e);
            };
            q({ x + half, 0, z0 }, { x - half, 0, z0 }, { x - half, top, z1 }, { x + half, top, z1 });
            q({ x - half, 0, z0 }, { x - foot, 0, z1 }, { x - half, top, z1 }, { x - half, top, z1 });
            q({ x + foot, 0, z1 }, { x + half, 0, z0 }, { x + half, top, z1 }, { x + half, top, z1 });
            q({ x - foot, 0, z1 }, { x - foot, 0, z2 }, { x - half, top, z2 }, { x - half, top, z1 });
            q({ x + foot, 0, z2 }, { x + foot, 0, z1 }, { x + half, top, z1 }, { x + half, top, z2 });
            q({ x - half, top, z1 }, { x - half, top, z2 }, { x + half, top, z2 }, { x + half, top, z1 });
            for (int k = 0; k < 5; ++k) {
                const float32 t = b.random.range(0.25f, 0.85f), e = b.random.chance(0.5f) ? 1.0f : -1.0f;
                bush(b, { x + e * (half + (foot - half) * t), top * (1.0f - t) - 0.1f, side * b.random.range(reach + 2.0f, 60.0f) }, b.random.range(0.8f, 1.5f));
            }
        }
    }

    // ─── Urban expressway ──────────────────────────────────────────────
    void expressway(Builder& b, int cell) const {
        Random& r = b.random;
        for (const float32 side : { -1.0f, 1.0f }) {
            guardRail(b, side);
            lampPosts(b, cell, side, 9.5f);
            const boolean barrier = valueNoise(b.s0 / 190.0f, side * 3.0f, 61u) > 0.36f;
            if (barrier) noiseBarrier(b, side * 11.2f);
            for (int k = 0; k < (barrier ? 3 : 7); ++k) {
                const float32 x = r.range(1.0f, 39.0f), d = side * r.range(13.8f, 18.0f), h = r.range(5.5f, 8.5f);
                if (layout_.isFree(b.s0 + x, d, 2.0f)) tree(b, { x, 0.0f, d }, h);
            }
            for (int k = 0; k < 6; ++k) bush(b, { r.range(1.0f, 39.0f), 0.0f, side * r.range(12.8f, 17.0f) }, r.range(0.6f, 1.2f));
            office(b, 3.0f + r.range(0.0f, 3.0f), 34.0f + r.range(0.0f, 3.0f), side, r.range(24.0f, 30.0f), 17.0f, 3 + r.index(7));
            if (r.chance(0.75f)) office(b, 6.0f, 32.0f, side, r.range(58.0f, 80.0f), 20.0f, 6 + r.index(12));
        }
    }

    void noiseBarrier(Builder& b, float32 z) const {
        MeshBuilder& m = b.m;
        const float32 h = 3.6f;
        for (float32 x = 0.0f; x < kCellLength - 0.1f; x += 4.0f) {
            const int panel = static_cast<int>(std::lround((b.s0 + x) / 4.0f));
            const boolean clear = (panel % 10 + 10) % 10 >= 7;   // three glazed panels in every ten
            m.ao(0.6f, 1.0f, 0.0f, 1.2f).matte(rgb(0xB4AFA3)).box({ x, 0.0f, z - 0.12f }, { x + 4.0f, 0.55f, z + 0.12f });
            if (clear) {
                m.noAo().color(rgb(0x8FB0AE)).material(Material::GLASS);
            } else {
                m.noAo().matte(panel % 2 == 0 ? rgb(0x8C9C86) : rgb(0x95A58F));
            }
            m.box({ x, 0.55f, z - 0.06f }, { x + 4.0f, h, z + 0.06f });
            if (!clear) {
                m.matte(rgb(0x7D8D78));
                for (float32 y = 1.05f; y < h - 0.2f; y += 0.5f) m.box({ x + 0.1f, y, z - 0.09f }, { x + 3.9f, y + 0.07f, z + 0.09f });
            }
            m.matte(rgb(0x6E777B), 0.3f).box({ x - 0.1f, 0.0f, z - 0.15f }, { x + 0.1f, h + 0.1f, z + 0.15f });
        }
    }

    // ─── Streets ───────────────────────────────────────────────────────
    void town(Builder& b, int cell) const {
        const boolean city = mood_.setting == Setting::CITY;
        for (const float32 side : { -1.0f, 1.0f }) {
            pavement(b, side);
            lampPosts(b, cell, side, 7.95f);
            streetTrees(b, cell, side, city);
            if (city) cityBlock(b, side); else gardens(b, side);
        }
    }

    /// Spans of [0, kCellLength] that are not taken by a crossing road.
    std::vector<std::pair<float32, float32>> openSpans(float32 s0, float32 margin) const {
        std::vector<std::pair<float32, float32>> spans{ { 0.0f, kCellLength } };
        for (const float32 j : layout_.junctions) {
            const float32 a = j + 6.0f - margin - s0, c = j + 20.0f + margin - s0;
            std::vector<std::pair<float32, float32>> next;
            for (const auto& [lo, hi] : spans) {
                if (c <= lo || a >= hi) { next.emplace_back(lo, hi); continue; }
                if (a > lo) next.emplace_back(lo, a);
                if (c < hi) next.emplace_back(c, hi);
            }
            spans = next;
        }
        return spans;
    }

    void pavement(Builder& b, float32 side) const {
        MeshBuilder& m = b.m;
        constexpr float32 radius = 3.5f;
        const Rgb stone = rgb(0xC9C6BE), slab = rgb(0xB3AFA6);
        const auto strip = [&](float32 x0, float32 x1, float32 d0, float32 d1) {   // d0 < d1 as distances
            if (x1 - x0 < 0.01f || d1 - d0 < 0.01f) return;
            const float32 z0 = side > 0.0f ? d0 : -d1, z1 = side > 0.0f ? d1 : -d0;
            m.quad({ x0, kKerbHeight, z1 }, { x1, kKerbHeight, z1 }, { x1, kKerbHeight, z0 }, { x0, kKerbHeight, z0 });
        };
        const auto wall = [&](const glm::vec2& p, const glm::vec2& q) {            // (x, |d|), facing the road
            const glm::vec3 a(p.x, 0.0f, side * p.y), c(q.x, 0.0f, side * q.y), up(0, kKerbHeight, 0);
            if (side > 0.0f) m.quad(c, a, a + up, c + up); else m.quad(a, c, c + up, a + up);
        };
        m.noAo();
        // Along the road.
        for (const auto& [lo, hi] : openSpans(b.s0, radius)) {
            for (float32 x = lo; x < hi - 0.01f; x += 5.0f) {
                const float32 e = std::min(x + 5.0f, hi);
                m.matte(stone);
                wall({ x, kKerbLine }, { e, kKerbLine });
                strip(x, e, kKerbLine, kKerbLine + 0.28f);
                m.color(slab).material(Material::PAVEMENT);
                strip(x, e, kKerbLine + 0.28f, kPavementEnd);
            }
        }
        // Rounded corners and the pavements that follow the crossing roads.
        for (const float32 j : layout_.junctions) {
            for (const int end : { -1, 1 }) {
                const float32 edge = (end < 0 ? j + 6.0f : j + 20.0f) - b.s0;   // kerb line of the crossing road
                const float32 dir  = static_cast<float32>(end);
                const float32 back = edge + dir * radius;
                if (back < 0.0f || back >= kCellLength) continue;   // the cell holding `back` draws the whole corner
                const glm::vec2 centre(back, kKerbLine + radius);
                glm::vec2 last(back, kKerbLine);
                for (int k = 1; k <= 6; ++k) {
                    const float32 a = 0.5f * kPi * static_cast<float32>(k) / 6.0f;
                    const glm::vec2 p = centre + radius * glm::vec2(-dir * std::sin(a), -std::cos(a));
                    m.matte(stone);
                    if (end < 0) wall(last, p); else wall(p, last);
                    m.color(slab).material(Material::PAVEMENT);
                    const glm::vec3 c0(centre.x, kKerbHeight, side * centre.y), p0(last.x, kKerbHeight, side * last.y), p1(p.x, kKerbHeight, side * p.y);
                    const uint32 first = m.vertex(c0, { 0, 1, 0 });
                    m.vertex(p0, { 0, 1, 0 });
                    m.vertex(p1, { 0, 1, 0 });
                    m.indices.insert(m.indices.end(), { first, first + 1, first + 2 });
                    last = p;
                }
                const float32 x0 = std::min(edge, back), x1 = std::max(edge, back);
                strip(x0, x1, centre.y, 150.0f);
                m.matte(stone);
                const glm::vec3 a(edge, 0.0f, side * centre.y), c(edge, 0.0f, side * 150.0f), up(0, kKerbHeight, 0);
                if (dir * side < 0.0f) m.quad(c, a, a + up, c + up); else m.quad(a, c, c + up, a + up);
            }
        }
    }

    void lampPosts(Builder& b, int cell, float32 side, float32 d) const {
        // Every 30 m, in step with the light pools of the shaders.
        const int first = static_cast<int>(std::ceil(static_cast<float32>(cell) * kCellLength / 30.0f));
        for (int k = first; static_cast<float32>(k) * 30.0f < b.s0 + kCellLength; ++k) {
            const float32 s = static_cast<float32>(k) * 30.0f, x = s - b.s0;
            if (!layout_.isFree(s, side * d, 1.0f)) continue;
            MeshBuilder& m = b.m;
            const float32 z = side * d, h = 7.6f, arm = side * (d - 6.0f);
            m.ao(0.7f, 1.0f, 0.0f, 1.0f).matte(rgb(0x5C656B), 0.35f);
            m.cylinder({ x, 0.0f, z }, { x, 0.9f, z }, 0.11f, 0.10f, 8, false);
            m.cylinder({ x, 0.9f, z }, { x, h, z }, 0.075f, 0.05f, 8, false);
            m.cylinder({ x, h - 0.05f, z }, { x, h + 0.35f, z - 0.6f * arm }, 0.05f, 0.04f, 6, false);
            m.cylinder({ x, h + 0.35f, z - 0.6f * arm }, { x, h + 0.40f, z - arm }, 0.04f, 0.04f, 6, false);
            const float32 zc = z - arm;
            m.bevelBox({ x - 0.16f, h + 0.36f, zc - 0.42f }, { x + 0.16f, h + 0.50f, zc + 0.42f }, 0.04f);
            m.color(rgb(0xF4EBD8)).material(Material::LUMINAIRE);
            m.box({ x - 0.11f, h + 0.33f, zc - 0.34f }, { x + 0.11f, h + 0.365f, zc + 0.34f }, true);
        }
    }

    void streetTrees(Builder& b, int cell, float32 side, boolean city) const {
        const float32 pitch = city ? 15.0f : 30.0f;
        const int first = static_cast<int>(std::ceil((static_cast<float32>(cell) * kCellLength - 7.5f) / pitch));
        for (int k = first; static_cast<float32>(k) * pitch + 7.5f < b.s0 + kCellLength; ++k) {
            const float32 s = static_cast<float32>(k) * pitch + 7.5f, x = s - b.s0, d = side * 9.0f;
            Random own(hash32(static_cast<uint32>(k)) ^ seed_ ^ (side > 0.0f ? 0x55u : 0xAAu));
            boolean blocked = own.chance(0.18f) || !layout_.isFree(s, d, 5.0f);
            for (const float32 c : layout_.crossings) blocked = blocked || std::abs(c - s) < 9.0f;
            if (blocked) continue;
            MeshBuilder& m = b.m;
            m.noAo().matte(rgb(0x6A5847));
            m.quad({ x - 0.6f, kKerbHeight + 0.01f, d + 0.6f }, { x + 0.6f, kKerbHeight + 0.01f, d + 0.6f },
                   { x + 0.6f, kKerbHeight + 0.01f, d - 0.6f }, { x - 0.6f, kKerbHeight + 0.01f, d - 0.6f });
            const float32 h = own.range(5.2f, 6.8f);
            // Clipped crowns keep clear of the carriageway and of the façades.
            m.noAo().matte(rgb(0x70563F)).cylinder({ x, kKerbHeight, d }, { x, 0.5f * h, d }, 0.12f, 0.08f, 6, false);
            m.ao(0.55f, 1.05f, 0.35f * h, h).matte(foliage(own, false));
            m.blob({ x, 0.70f * h, d }, { 1.55f, 0.30f * h, 1.45f }, 5, 7, 0.09f, own.next());
            m.blob({ x + own.range(-0.7f, 0.7f), 0.84f * h, d + own.range(-0.5f, 0.5f) }, { 1.05f, 0.20f * h, 1.0f }, 4, 6, 0.10f, own.next());
        }
    }

    // ─── Buildings ─────────────────────────────────────────────────────
    static constexpr float32 kStorey = 3.2f;

    void cityBlock(Builder& b, float32 side) const {
        Random& r = b.random;
        constexpr Rgb plaster[] = { rgb(0xE3D3B8), rgb(0xD9BFA3), rgb(0xCFC7B8), rgb(0xE8E0D0), rgb(0xC98F72),
                                    rgb(0xB96F55), rgb(0xD8C08C), rgb(0xBFC8CC), rgb(0xAAB7B0), rgb(0xE2C7B4) };
        for (const auto& [lo, hi] : openSpans(b.s0, 3.6f)) {
            float32 x = lo;
            while (hi - x > 7.0f) {
                float32 w = r.range(11.0f, 19.0f);
                if (hi - x - w < 7.0f) w = hi - x;
                const int storeys = 3 + r.index(4);
                if (r.chance(0.10f) && w < 20.0f) {
                    pocketPark(b, x, x + w, side);
                } else {
                    const float32 front = kPavementEnd + (r.chance(0.25f) ? 1.6f : 0.0f);
                    apartment(b, x + 0.04f, x + w - 0.04f, side, front, 13.0f, storeys, plaster[r.index(10)], r.chance(0.62f));
                }
                x += w;
            }
            if (hi - lo > 14.0f) {
                office(b, lo + 1.0f, hi - 1.0f, side, r.range(38.0f, 48.0f), 16.0f, 5 + r.index(8));
                if (r.chance(0.5f)) office(b, lo + 3.0f, hi - 3.0f, side, r.range(78.0f, 105.0f), 18.0f, 9 + r.index(10));
            }
        }
    }

    /// Wall with a window grid. a → c runs along the ground so that the outside is on the right-hand side of it.
    void facadeWall(MeshBuilder& m, const glm::vec3& a, const glm::vec3& c, float32 h, int storeys, float32 pitch) const {
        const float32 columns = std::max(1.0f, std::round(glm::length(c - a) / pitch));
        const glm::vec3 up(0, h, 0);
        m.quad(a, c, c + up, a + up, { 0.0f, 0.0f }, { columns, static_cast<float32>(storeys) });
    }

    /// Four walls around [x0, x1] x [front, front + depth] on one side of the road.
    void walls(MeshBuilder& m, float32 x0, float32 x1, float32 y, float32 side, float32 front, float32 depth,
               float32 h, int storeys, float32 pitch) const {
        const float32 z0 = side * front, z1 = side * (front + depth);
        const glm::vec3 a(x0, y, z0), c(x1, y, z0), e(x1, y, z1), f(x0, y, z1);
        if (side > 0.0f) {
            facadeWall(m, c, a, h, storeys, pitch);
            facadeWall(m, a, f, h, storeys, pitch);
            facadeWall(m, f, e, h, storeys, pitch);
            facadeWall(m, e, c, h, storeys, pitch);
        } else {
            facadeWall(m, a, c, h, storeys, pitch);
            facadeWall(m, c, e, h, storeys, pitch);
            facadeWall(m, e, f, h, storeys, pitch);
            facadeWall(m, f, a, h, storeys, pitch);
        }
    }

    static void slabBox(MeshBuilder& m, float32 x0, float32 x1, float32 y0, float32 y1, float32 side, float32 d0, float32 d1) {
        m.box({ x0, y0, std::min(side * d0, side * d1) }, { x1, y1, std::max(side * d0, side * d1) }, true);
    }

    void apartment(Builder& b, float32 x0, float32 x1, float32 side, float32 front, float32 depth, int storeys,
                   const Rgb& wall, boolean shop) const {
        MeshBuilder& m = b.m;
        Random& r = b.random;
        const uint8 seed = static_cast<uint8>(1 + r.index(250));
        const float32 base = 3.9f, h = kStorey * static_cast<float32>(storeys);

        if (front > kPavementEnd + 0.1f) {
            m.noAo().color(rgb(0xB3AFA6)).material(Material::PAVEMENT);
            const float32 z0 = side * kPavementEnd, z1 = side * front;
            m.quad({ x0, kKerbHeight, std::max(z0, z1) }, { x1, kKerbHeight, std::max(z0, z1) },
                   { x1, kKerbHeight, std::min(z0, z1) }, { x0, kKerbHeight, std::min(z0, z1) });
        }
        // Ground floor: shop windows or a rusticated base.
        m.ao(0.72f, 1.0f, 0.0f, base);
        if (shop) {
            m.color(scaled(wall, 0.62f)).material(Material::FACADE, 2, seed);
            walls(m, x0, x1, 0.0f, side, front, depth, base, 1, 4.2f);
            constexpr Rgb signs[] = { rgb(0x2F5D62), rgb(0x8C3B32), rgb(0x3D4F7C), rgb(0xC58B2B), rgb(0x4B5B4A), rgb(0xEDE6D8), rgb(0x2B2D33) };
            const Rgb brand = signs[r.index(7)];
            m.noAo().matte(brand);
            slabBox(m, x0 + 0.4f, x1 - 0.4f, 3.15f, 3.75f, side, front - 0.12f, front);
            if (r.chance(0.55f)) {
                const float32 a0 = x0 + 0.8f, a1 = x1 - 0.8f;
                const int stripes = std::max(4, static_cast<int>((a1 - a0) / 0.7f));
                for (int k = 0; k < stripes; ++k) {
                    const float32 u0 = a0 + (a1 - a0) * static_cast<float32>(k) / static_cast<float32>(stripes);
                    const float32 u1 = a0 + (a1 - a0) * static_cast<float32>(k + 1) / static_cast<float32>(stripes);
                    m.matte(k % 2 ? rgb(0xF3EEE2) : brand);
                    const glm::vec3 p(u0, 3.1f, side * front), q(u1, 3.1f, side * front), out(0, -0.55f, -side * 1.35f);
                    if (side > 0.0f) m.quad(p + out, q + out, q, p); else m.quad(q + out, p + out, p, q);
                    m.quad(side > 0.0f ? q + out : p + out, side > 0.0f ? p + out : q + out,
                           (side > 0.0f ? p + out : q + out) - glm::vec3(0, -0.02f, 0) - glm::vec3(0, 0.22f, 0),
                           (side > 0.0f ? q + out : p + out) - glm::vec3(0, 0.20f, 0));
                }
            }
        } else {
            m.color(scaled(wall, 0.78f)).material(Material::FACADE, 0, seed);
            walls(m, x0, x1, 0.0f, side, front, depth, base, 1, 2.6f);
            m.noAo().matte(rgb(0x4A3B33), 0.3f);
            const float32 door = x0 + (x1 - x0) * r.range(0.3f, 0.7f);
            slabBox(m, door - 0.65f, door + 0.65f, 0.13f, 2.5f, side, front - 0.05f, front);
            m.matte(rgb(0xD8D2C6));
            slabBox(m, door - 0.95f, door + 0.95f, 2.55f, 2.72f, side, front - 0.65f, front);
        }
        m.noAo().matte(scaled(wall, 1.06f));
        slabBox(m, x0, x1, base, base + 0.22f, side, front - 0.10f, front);

        m.noAo().color(wall).material(Material::FACADE, 0, seed);
        walls(m, x0, x1, base, side, front, depth, h, storeys, 2.7f);

        // Balconies in a regular bay.
        if (r.chance(0.45f)) {
            const float32 c = x0 + (x1 - x0) * (r.chance(0.5f) ? 0.28f : 0.72f);
            for (int k = 0; k < storeys; ++k) {
                const float32 y = base + kStorey * static_cast<float32>(k) + 0.10f;
                m.matte(rgb(0xD5D0C6));
                slabBox(m, c - 1.7f, c + 1.7f, y - 0.14f, y, side, front - 1.2f, front);
                m.matte(rgb(0x54585C), 0.3f);
                slabBox(m, c - 1.7f, c + 1.7f, y + 0.90f, y + 0.96f, side, front - 1.2f, front - 1.14f);
                for (float32 u = -1.7f; u <= 1.71f; u += 0.34f) slabBox(m, c + u - 0.015f, c + u + 0.015f, y, y + 0.92f, side, front - 1.19f, front - 1.15f);
            }
        }

        const float32 top = base + h;
        if (r.chance(0.45f)) {
            mansard(b, x0, x1, top, side, front, depth);
        } else {
            m.matte(scaled(wall, 1.05f));
            slabBox(m, x0, x1, top, top + 0.30f, side, front - 0.28f, front + depth);
            m.matte(rgb(0x8B8A86));
            slabBox(m, x0 + 0.2f, x1 - 0.2f, top + 0.3f, top + 0.34f, side, front + 0.1f, front + depth - 0.2f);
            rooftop(b, x0, x1, top + 0.3f, side, front, depth);
        }
    }

    void rooftop(Builder& b, float32 x0, float32 x1, float32 y, float32 side, float32 front, float32 depth) const {
        Random& r = b.random;
        for (int k = 0; k < 3; ++k) {
            const float32 w = r.range(1.2f, 2.8f), u = r.range(x0 + 1.0f, std::max(x0 + 1.1f, x1 - 1.0f - w)), z = r.range(front + 2.0f, front + depth - 4.0f);
            b.m.matte(k == 0 ? rgb(0xA9A49A) : rgb(0xBCC1C3), 0.2f);
            slabBox(b.m, u, u + w, y, y + r.range(0.8f, k == 0 ? 2.4f : 1.4f), side, z, z + r.range(1.0f, 2.4f));
        }
    }

    void mansard(Builder& b, float32 x0, float32 x1, float32 y, float32 side, float32 front, float32 depth) const {
        MeshBuilder& m = b.m;
        constexpr Rgb tiles[] = { rgb(0x8C4A3A), rgb(0x59616B), rgb(0x9C5B43), rgb(0x6A5A52) };
        const Rgb tile = tiles[b.random.index(4)];
        const float32 rise = 2.9f, inset = 1.7f;
        m.matte(rgb(0xE6E0D4));
        slabBox(m, x0, x1, y, y + 0.20f, side, front - 0.25f, front + depth);
        m.matte(tile);
        const float32 y0 = y + 0.2f, y1 = y0 + rise;
        const glm::vec3 a(x0, y0, side * front), c(x1, y0, side * front), a1(x0, y1, side * (front + inset)), c1(x1, y1, side * (front + inset));
        if (side > 0.0f) m.quad(c, a, a1, c1); else m.quad(a, c, c1, a1);
        slabBox(m, x0, x1, y0, y1, side, front + inset, front + depth);
        const int n = std::max(1, static_cast<int>((x1 - x0) / 3.6f));
        for (int k = 0; k < n; ++k) {
            const float32 u = x0 + (x1 - x0) * (static_cast<float32>(k) + 0.5f) / static_cast<float32>(n);
            m.noAo().matte(rgb(0xE6E0D4));
            slabBox(m, u - 0.65f, u + 0.65f, y0 + 0.5f, y0 + 2.1f, side, front + 0.35f, front + inset);
            m.color(rgb(0xE6E0D4)).material(Material::FACADE, 3, static_cast<uint8>(1 + b.random.index(250)));
            const glm::vec3 p(u - 0.6f, y0 + 0.55f, side * (front + 0.34f)), q(u + 0.6f, y0 + 0.55f, side * (front + 0.34f)), up(0, 1.45f, 0);
            if (side > 0.0f) m.quad(q, p, p + up, q + up); else m.quad(p, q, q + up, p + up);
        }
    }

    void office(Builder& b, float32 x0, float32 x1, float32 side, float32 front, float32 depth, int storeys) const {
        for (const float32 s : { x0, 0.5f * (x0 + x1), x1 }) if (!layout_.isFree(b.s0 + s, side * front, 2.0f)) return;
        MeshBuilder& m = b.m;
        Random& r = b.random;
        constexpr Rgb skins[] = { rgb(0xC9CDCF), rgb(0xB7B1A5), rgb(0x9FAAB1), rgb(0xD9D4C8), rgb(0xA89C8E), rgb(0x8797A3) };
        const Rgb wall = skins[r.index(6)];
        const float32 h = 3.4f * static_cast<float32>(storeys);
        m.ao(0.75f, 1.0f, 0.0f, 6.0f).color(wall).material(Material::FACADE, r.chance(0.7f) ? 1 : 0, static_cast<uint8>(1 + r.index(250)));
        walls(m, x0, x1, 0.0f, side, front, depth, h, storeys, r.range(2.6f, 3.8f));
        m.noAo().matte(scaled(wall, 0.92f));
        slabBox(m, x0 - 0.15f, x1 + 0.15f, h, h + 0.7f, side, front - 0.15f, front + depth);
        rooftop(b, x0, x1, h + 0.7f, side, front, depth);
    }

    void pocketPark(Builder& b, float32 x0, float32 x1, float32 side) const {
        MeshBuilder& m = b.m;
        Random& r = b.random;
        m.noAo().matte(rgb(0x6E9A4C));
        slabBox(m, x0, x1, 0.0f, 0.16f, side, kPavementEnd, kPavementEnd + 13.0f);
        for (int k = 0; k < 4; ++k) {
            const float32 d = side * (kPavementEnd + r.range(2.5f, 11.0f)), x = r.range(x0 + 2.0f, x1 - 2.0f), h = r.range(5.5f, 8.5f);
            broadleaf(b, { x, 0.1f, d }, h);
        }
        for (float32 x = x0 + 0.7f; x < x1 - 0.3f; x += 1.3f) bush(b, { x, 0.1f, side * (kPavementEnd + 0.7f) }, 0.75f);
        const float32 c = 0.5f * (x0 + x1);
        m.noAo().matte(rgb(0x8A6442));
        slabBox(m, c - 0.9f, c + 0.9f, 0.52f, 0.60f, side, kPavementEnd - 1.0f, kPavementEnd - 0.55f);
        slabBox(m, c - 0.9f, c + 0.9f, 0.75f, 1.02f, side, kPavementEnd - 0.56f, kPavementEnd - 0.50f);
        m.matte(rgb(0x4C5256));
        for (const float32 u : { -0.75f, 0.75f }) slabBox(m, c + u - 0.04f, c + u + 0.04f, 0.13f, 0.9f, side, kPavementEnd - 0.95f, kPavementEnd - 0.5f);
    }

    /// Roof ridge along s with overhanging eaves; `half_*` are measured at the eaves.
    static void gable(MeshBuilder& m, const glm::vec3& c, float32 half_x, float32 half_z, float32 rise, const Rgb& end_wall) {
        const glm::vec3 a = c + glm::vec3(-half_x, 0, -half_z), b = c + glm::vec3(half_x, 0, -half_z);
        const glm::vec3 d = c + glm::vec3(-half_x, 0, half_z),  e = c + glm::vec3(half_x, 0, half_z);
        const glm::vec3 r0 = c + glm::vec3(-half_x, rise, 0),   r1 = c + glm::vec3(half_x, rise, 0);
        m.quad(b, a, r0, r1);
        m.quad(d, e, r1, r0);
        const glm::vec3 t(0, -0.18f, 0);
        m.quad(b + t, a + t, a, b);
        m.quad(d + t, e + t, e, d);
        m.matte(end_wall);
        const glm::vec3 in(0.45f, 0, 0);
        m.triangle(a + in, d + in, r0 + in);
        m.triangle(e - in, b - in, r1 - in);
    }

    /// Detached house, `toward` = z direction of its street front.
    void house(Builder& b, const glm::vec3& at, float32 length, float32 depth, int storeys,
               const Rgb& wall, const Rgb& roof, float32 toward) const {
        MeshBuilder& m = b.m;
        const float32 h = 2.9f * static_cast<float32>(storeys), side = -toward;
        const float32 x0 = at.x - 0.5f * length, x1 = at.x + 0.5f * length;
        const float32 front = std::abs(at.z) - 0.5f * depth;
        m.ao(0.72f, 1.0f, at.y, at.y + 2.5f).color(wall).material(Material::FACADE, 3, static_cast<uint8>(1 + b.random.index(250)));
        walls(m, x0, x1, at.y, side, front, depth, h, storeys, 2.9f);
        m.noAo().matte(roof);
        gable(m, { at.x, at.y + h - 0.05f, at.z }, 0.5f * length + 0.45f, 0.5f * depth + 0.55f, 0.42f * depth, wall);
        m.matte(rgb(0x9A5A46));
        const float32 cx = at.x + 0.28f * length;
        m.box({ cx - 0.35f, at.y + h + 0.5f, at.z - 0.35f }, { cx + 0.35f, at.y + h + 0.42f * depth + 0.9f, at.z + 0.35f });
        m.matte(rgb(0x5B4334), 0.3f);
        slabBox(m, at.x - 0.55f, at.x + 0.55f, at.y, at.y + 2.15f, side, front - 0.06f, front);
        m.matte(scaled(roof, 0.95f));
        slabBox(m, at.x - 1.0f, at.x + 1.0f, at.y + 2.35f, at.y + 2.48f, side, front - 1.0f, front);
    }

    void gardens(Builder& b, float32 side) const {
        Random& r = b.random;
        MeshBuilder& m = b.m;
        constexpr Rgb plaster[] = { rgb(0xF0E8D8), rgb(0xE8D6B4), rgb(0xEFE9E2), rgb(0xD9C2A6), rgb(0xE6C9B6), rgb(0xC9D3D2) };
        constexpr Rgb tiles[]   = { rgb(0xA8523B), rgb(0x8E4536), rgb(0x5D646C), rgb(0xB56A48) };
        for (const auto& [lo, hi] : openSpans(b.s0, 3.6f)) {
            if (hi - lo < 14.0f) continue;
            const int lots = std::max(1, static_cast<int>((hi - lo) / 19.0f));
            const float32 w = (hi - lo) / static_cast<float32>(lots);
            for (int k = 0; k < lots; ++k) {
                const float32 x0 = lo + w * static_cast<float32>(k), c = x0 + 0.5f * w + r.range(-1.0f, 1.0f);
                const float32 depth = r.range(8.0f, 10.0f), setback = r.range(4.0f, 7.5f), length = std::min(w - 5.0f, r.range(10.0f, 13.5f));
                const Rgb wall = plaster[r.index(6)], roof = tiles[r.index(4)];
                house(b, { c, 0.0f, side * (kPavementEnd + setback + 0.5f * depth) }, length, depth, 1 + r.index(2), wall, roof, -side);
                // Garden front: hedge or picket fence with a gap for the path.
                const boolean hedge = r.chance(0.5f);
                const Rgb green = scaled(rgb(0x5C8A41), r.range(0.9f, 1.1f));
                for (const auto& [a, e] : { std::pair{ x0 + 0.4f, c - 1.0f }, std::pair{ c + 1.0f, x0 + w - 0.4f } }) {
                    if (e - a < 1.0f) continue;
                    if (hedge) {
                        m.ao(0.6f, 1.0f, 0.0f, 0.9f).matte(green);
                        const float32 z0 = side * (kPavementEnd + 0.15f), z1 = side * (kPavementEnd + 0.95f);
                        m.bevelBox({ a, 0.0f, std::min(z0, z1) }, { e, 1.05f, std::max(z0, z1) }, 0.14f);
                    } else {
                        m.noAo().matte(rgb(0xF1EEE6));
                        for (const float32 y : { 0.35f, 0.75f }) slabBox(m, a, e, y, y + 0.07f, side, kPavementEnd + 0.24f, kPavementEnd + 0.28f);
                        for (float32 u = a; u < e; u += 0.36f) slabBox(m, u, u + 0.10f, 0.05f, 1.0f, side, kPavementEnd + 0.19f, kPavementEnd + 0.24f);
                    }
                }
                m.noAo().matte(rgb(0xC2B8A6));
                slabBox(m, c - 0.7f, c + 0.7f, 0.0f, 0.10f, side, kPavementEnd, kPavementEnd + setback);
                const float32 tx = r.chance(0.5f) ? x0 + 2.2f : x0 + w - 2.2f, h = r.range(4.5f, 7.0f);
                tree(b, { tx, 0.0f, side * (kPavementEnd + r.range(2.6f, 3.6f)) }, h);
                for (int j = 0; j < 3; ++j) bush(b, { r.range(x0 + 1.5f, x0 + w - 1.5f), 0.0f, side * (kPavementEnd + r.range(1.8f, 3.2f)) }, r.range(0.45f, 0.8f));
                tree(b, { x0 + r.range(1.0f, w - 1.0f), 0.0f, side * (kPavementEnd + r.range(20.0f, 34.0f)) }, r.range(7.0f, 11.0f));
            }
        }
        for (int k = 0; k < 5; ++k) {
            const float32 x = r.range(0.0f, kCellLength), d = side * r.range(48.0f, 120.0f), h = r.range(8.0f, 12.0f);
            if (layout_.isFree(b.s0 + x, d, 4.0f)) tree(b, { x, 0.0f, d }, h);
        }
    }

    const Mood&   mood_;
    uint32        seed_;
    const Layout& layout_;
};

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_SCENERY_HPP
