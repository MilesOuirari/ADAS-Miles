#ifndef MILES_TOOLS_VIEW_ASSEMBLY_HPP
#define MILES_TOOLS_VIEW_ASSEMBLY_HPP

/**
 * @file assembly.hpp
 * @brief Collects the parts of one model, bakes the light and packs the vertices.
 */

#include "../../src/view/models.hpp"
#include "solid.hpp"

#include <string_view>

namespace miles::view::build {

struct Surface {
    Material material = Material::MATTE;
    uint32_t color    = 0xFFFFFF;    ///< sRGB
    uint8_t  bone     = 0;
};

/// Evenly spread directions of the upper half space, denser towards the pole.
inline std::vector<V3> hemisphere(int n) {
    std::vector<V3> d;
    for (int i = 0; i < n; ++i) {
        const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(n), a = 2.39996323f * static_cast<float>(i);
        d.push_back({std::sqrt(u) * std::cos(a), std::sqrt(1.0f - u), std::sqrt(u) * std::sin(a)});
    }
    return d;
}

struct Ray { V3 from, dir; };

/// First point of the shape along a ray.
inline bool trace(const Field& shape, const Ray& ray, V3& p) {
    const V3 dir = normalize(ray.dir);
    float t = 0;
    for (int i = 0; i < 400 && t < 6.0f; ++i) {
        p = ray.from + t * dir;
        const float d = shape(p);
        if (d < 0.0003f) return true;
        t += clamp(0.5f * d, 0.0003f, 0.05f);
    }
    return false;
}

class Assembly {
public:
    int surface(Surface s) { surfaces_.push_back(s); return static_cast<int>(surfaces_.size()) - 1; }

    // ─── Parts ─────────────────────────────────────────────────────────
    void solid(const Solid& m, const Field& shape, const M4& place = {}) {
        std::map<std::pair<uint32_t, int>, uint32_t> known;     // one vertex per surface that meets here
        for (size_t i = 0; i < m.t.size(); ++i) for (const uint32_t v : m.t[i]) {
            const auto [k, fresh] = known.try_emplace({v, m.s[i]}, static_cast<uint32_t>(corners_.size()));
            if (fresh) add(place, m.p[v], gradient(shape, m.p[v]), m.s[i]);
            indices_.push_back(k->second);
        }
    }
    /// Skin on a shape: a grid of rays (u, v in 0..1) is shot at it, what they hit is covered
    /// `lift` above the surface. Gives lamps, windows and trim clean outlines on a free form.
    void patch(const Field& shape, int nu, int nv, const std::function<Ray(float, float)>& ray, int surface, float lift = 0.003f, bool both = true) {
        std::vector<int> at(static_cast<size_t>((nu + 1) * (nv + 1)), -1);
        std::vector<Corner> grid(at.size());
        const auto id = [nu](int i, int j) { return static_cast<size_t>(j * (nu + 1) + i); };
        for (int j = 0; j <= nv; ++j) for (int i = 0; i <= nu; ++i) {
            const Ray r = ray(static_cast<float>(i) / static_cast<float>(nu), static_cast<float>(j) / static_cast<float>(nv));
            V3 p = r.from;
            if (!trace(shape, r, p)) continue;
            const V3 n = normalize(gradient(shape, p, 0.004f));
            grid[id(i, j)] = {p + lift * n, n, surface};
            at[id(i, j)] = 0;
        }
        for (const float side : {1.0f, -1.0f}) {
            if (side < 0 && !both) break;
            std::vector<uint32_t> index(at.size());
            for (size_t k = 0; k < at.size(); ++k) if (at[k] == 0) index[k] = add({}, {grid[k].p.x, grid[k].p.y, side * grid[k].p.z}, {grid[k].n.x, grid[k].n.y, side * grid[k].n.z}, surface);
            for (int j = 0; j < nv; ++j) for (int i = 0; i < nu; ++i) {
                const size_t q[4] = {id(i, j), id(i + 1, j), id(i + 1, j + 1), id(i, j + 1)};
                if (at[q[0]] || at[q[1]] || at[q[2]] || at[q[3]]) continue;
                const V3 across = cross(grid[q[2]].p - grid[q[0]].p, grid[q[3]].p - grid[q[1]].p);
                const bool turned = (dot(across, grid[q[0]].n) < 0) != (side < 0);
                for (const int k : {0, 1, 2, 0, 2, 3}) indices_.push_back(index[q[turned ? 3 - k : k]]);
            }
        }
    }
    /// Narrow band along a line on a shape, given by rays (t in 0..1).
    void band(const Field& shape, int n, const std::function<Ray(float)>& ray, float width, int surface, float lift = 0.004f, bool both = true) {
        std::vector<V3> p;
        for (int i = 0; i <= n; ++i) {
            const Ray r = ray(static_cast<float>(i) / static_cast<float>(n));
            V3 q = r.from;
            if (trace(shape, r, q)) p.push_back(q);
        }
        if (p.size() < 2) return;
        std::vector<uint32_t> index[2];
        for (size_t i = 0; i < p.size(); ++i) {
            const V3 along = p[std::min(i + 1, p.size() - 1)] - p[i ? i - 1 : 0];
            const V3 beside = normalize(cross(gradient(shape, p[i], 0.004f), along));
            for (const float d : {-0.5f, 0.5f}) {
                const V3 q = toSurface(shape, p[i] + d * width * beside, 0.01f, 3), n0 = normalize(gradient(shape, q, 0.004f)), e = q + lift * n0;
                index[0].push_back(add({}, e, n0, surface));
                index[1].push_back(add({}, {e.x, e.y, -e.z}, {n0.x, n0.y, -n0.z}, surface));
            }
        }
        constexpr uint32_t kCorners[2][6] = {{0, 3, 1, 0, 2, 3}, {0, 1, 3, 0, 3, 2}};     // the mirror image turns the other way round
        for (uint32_t i = 0; i + 1 < p.size(); ++i) for (int side = 0; side < (both ? 2 : 1); ++side)
            for (const uint32_t k : kCorners[side]) indices_.push_back(index[side][2 * i + k]);
    }
    /// Pipe from a to b.
    void tube(V3 a, V3 b, float ra, float rb, int segments, int surface, const M4& place = {}, bool caps = true) {
        const V3 axis = normalize(b - a), ref = std::fabs(axis.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0};
        const V3 u = normalize(cross(ref, axis)), v = cross(axis, u);
        for (int k = 0; k < segments; ++k) {
            const auto dir = [&](int i) {
                const float t = 2 * kPi * static_cast<float>(i) / static_cast<float>(segments);
                return std::cos(t) * u + std::sin(t) * v;
            };
            const V3 d0 = dir(k), d1 = dir(k + 1);
            quad(place, a + ra * d0, a + ra * d1, b + rb * d1, b + rb * d0, d0, d1, d1, d0, surface);
            if (caps) {
                triangle(place, b, b + rb * d0, b + rb * d1, axis, surface);
                triangle(place, a, a + ra * d1, a + ra * d0, -axis, surface);
            }
        }
    }
    /// Body of revolution around the z axis; profile = (radius, z), outside to the right of its direction.
    void lathe(const std::vector<V2>& profile, V3 centre, int segments, int surface, const M4& place = {}) {
        for (size_t i = 0; i + 1 < profile.size(); ++i) {
            const V2 a = profile[i], b = profile[i + 1], d = b - a;
            const V2 n = (1.0f / std::max(length2(d), 1e-6f)) * V2{d.y, -d.x};
            for (int k = 0; k < segments; ++k) {
                const auto at = [&](V2 q, int s) {
                    const float t = 2 * kPi * static_cast<float>(s) / static_cast<float>(segments);
                    return centre + V3{q.x * std::cos(t), q.x * std::sin(t), q.y};
                };
                const auto dir = [&](int s) {
                    const float t = 2 * kPi * static_cast<float>(s) / static_cast<float>(segments);
                    return V3{n.x * std::cos(t), n.x * std::sin(t), n.y};
                };
                quad(place, at(a, k), at(a, k + 1), at(b, k + 1), at(b, k), dir(k), dir(k + 1), dir(k + 1), dir(k), surface);
            }
        }
    }
    /// Box with flat faces.
    void block(V3 lo, V3 hi, int surface, const M4& place = {}) {
        const auto p = [&](int x, int y, int z) { return V3{x ? hi.x : lo.x, y ? hi.y : lo.y, z ? hi.z : lo.z}; };
        const auto face = [&](V3 a, V3 b, V3 c, V3 d, V3 n) { quad(place, a, b, c, d, n, n, n, n, surface); };
        face(p(1, 0, 1), p(1, 0, 0), p(1, 1, 0), p(1, 1, 1), {1, 0, 0});
        face(p(0, 0, 0), p(0, 0, 1), p(0, 1, 1), p(0, 1, 0), {-1, 0, 0});
        face(p(0, 1, 1), p(1, 1, 1), p(1, 1, 0), p(0, 1, 0), {0, 1, 0});
        face(p(0, 0, 0), p(1, 0, 0), p(1, 0, 1), p(0, 0, 1), {0, -1, 0});
        face(p(0, 0, 1), p(1, 0, 1), p(1, 1, 1), p(0, 1, 1), {0, 0, 1});
        face(p(1, 0, 0), p(0, 0, 0), p(0, 1, 0), p(1, 1, 0), {0, 0, -1});
    }
    /// Box with round edges; `steps` faces across half an edge.
    void pillow(V3 lo, V3 hi, float radius, int steps, int surface, const M4& place = {}) {
        const V3 centre = 0.5f * (lo + hi), half = 0.5f * (hi - lo), core = half - V3{radius, radius, radius};
        std::vector<float> line;                          // -1 .. 1 along a side, > 1 on the rounding
        for (int k = steps; k > 0; --k) line.push_back(-1.0f - std::tan(0.25f * kPi * static_cast<float>(k) / static_cast<float>(steps)));
        line.push_back(-1.0f);
        for (size_t k = line.size(); k-- > 0;) line.push_back(-line[k]);
        const V3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        const auto length_of = [&](int a) { return a == 0 ? core.x : a == 1 ? core.y : core.z; };
        for (int a = 0; a < 3; ++a) for (const float f : {-1.0f, 1.0f}) {
            const V3 n = f * axes[a], u = axes[(a + 1) % 3], v = f * axes[(a + 2) % 3];
            const float hn = length_of(a), hu = length_of((a + 1) % 3), hv = length_of((a + 2) % 3);
            const auto at = [&](float s, float t, V3& normal) {
                const float su = clamp(s, -1, 1), tv = clamp(t, -1, 1);
                normal = normalize(n + (s - su) * u + (t - tv) * v);
                return centre + hn * n + su * hu * u + tv * hv * v + radius * normal;
            };
            for (size_t j = 0; j + 1 < line.size(); ++j) for (size_t i = 0; i + 1 < line.size(); ++i) {
                V3 na, nb, nc, nd;
                const V3 pa = at(line[i], line[j], na), pb = at(line[i + 1], line[j], nb), pc = at(line[i + 1], line[j + 1], nc), pd = at(line[i], line[j + 1], nd);
                quad(place, pa, pb, pc, pd, na, nb, nc, nd, surface);
            }
        }
    }
    void triangle(const M4& place, V3 a, V3 b, V3 c, V3 n, int surface) {
        for (const V3 p : {a, b, c}) indices_.push_back(add(place, p, n, surface));
    }
    /// Corners counter-clockwise seen from outside.
    void quad(const M4& place, V3 a, V3 b, V3 c, V3 d, V3 na, V3 nb, V3 nc, V3 nd, int surface) {
        const uint32_t i = add(place, a, na, surface);
        add(place, b, nb, surface);
        add(place, c, nc, surface);
        add(place, d, nd, surface);
        for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) indices_.push_back(i + k);
    }

    // ─── Result ────────────────────────────────────────────────────────
    RayTree rays() const {
        std::vector<std::array<V3, 3>> t;
        for (size_t i = 0; i + 2 < indices_.size(); i += 3)
            t.push_back({corners_[indices_[i]].p, corners_[indices_[i + 1]].p, corners_[indices_[i + 2]].p});
        return RayTree(std::move(t));
    }

    /// Vertices with baked sky light. `rays` may come from a finer version of the model.
    Lod pack(const RayTree& rays) const {
        const std::vector<V3> sky = hemisphere(160);
        Lod out;
        std::unordered_map<std::string_view, uint32_t> known;
        std::vector<Vertex> all(corners_.size());
        for (size_t i = 0; i < corners_.size(); ++i) {
            const Corner& c = corners_[i];
            const Surface& s = surfaces_[static_cast<size_t>(c.surface)];
            Vertex& v = all[i];
            v.pos[0] = fixed(c.p.x);
            v.pos[1] = fixed(c.p.y);
            v.pos[2] = fixed(c.p.z);
            v.bone = s.bone;
            v.material = static_cast<uint8_t>(s.material);
            const auto part = [](float n) { return static_cast<uint32_t>(std::lround(clamp(n, -1, 1) * 511.0f)) & 1023u; };
            v.normal = part(c.n.x) | part(c.n.y) << 10 | part(c.n.z) << 20;
            for (int k = 0; k < 3; ++k) v.color[k] = static_cast<uint8_t>(s.color >> (16 - 8 * k));
            v.ao = static_cast<uint8_t>(std::lround(255.0f * openness(rays, sky, c.p, c.n)));
        }
        std::vector<uint32_t> number(all.size());
        for (size_t i = 0; i < all.size(); ++i) {
            const std::string_view key(reinterpret_cast<const char*>(&all[i]), sizeof(Vertex));
            const auto [k, fresh] = known.try_emplace(key, static_cast<uint32_t>(out.vertices.size()));
            if (fresh) out.vertices.push_back(all[i]);
            number[i] = k->second;
        }
        for (size_t i = 0; i + 2 < indices_.size(); i += 3) {
            const uint32_t a = number[indices_[i]], b = number[indices_[i + 1]], c = number[indices_[i + 2]];
            if (a == b || b == c || a == c) continue;
            for (const uint32_t k : {a, b, c}) out.indices.push_back(static_cast<uint16_t>(k));
        }
        return out;
    }

    static std::vector<uint8_t> groundShadow(const RayTree& rays, V3 size) {
        const std::vector<V3> sky = hemisphere(400);
        std::vector<uint8_t> out;
        const float length = size.x + 2 * kShadowMargin, width = size.z + 2 * kShadowMargin;
        for (int j = 0; j < kShadowLength; ++j) for (int i = 0; i < kShadowWidth; ++i) {
            const V3 p{((static_cast<float>(j) + 0.5f) / kShadowLength - 0.5f) * length, 0.002f,
                       ((static_cast<float>(i) + 0.5f) / kShadowWidth - 0.5f) * width};
            int hidden = 0;
            for (const V3 d : sky) hidden += rays.hit(p, d, 6.0f);
            // Fades out evenly around the model, long before the border of the texture shows.
            const V2 beyond{std::max(std::fabs(p.x) - 0.5f * size.x, 0.0f), std::max(std::fabs(p.z) - 0.5f * size.z, 0.0f)};
            const float open = 1.0f - smoothstep(0.0f, 0.92f * kShadowMargin, length2(beyond));
            const float dark = std::pow(static_cast<float>(hidden) / static_cast<float>(sky.size()), 1.25f) * open;
            out.push_back(static_cast<uint8_t>(std::lround(255.0f * dark)));
        }
        return out;
    }
    size_t triangles() const { return indices_.size() / 3; }

private:
    struct Corner { V3 p, n; int surface; };

    uint32_t add(const M4& place, V3 p, V3 n, int surface) {
        const V4 d = place * V4{n.x, n.y, n.z, 0};
        corners_.push_back({transformPoint(place, p), normalize({d.x, d.y, d.z}), surface});
        return static_cast<uint32_t>(corners_.size() - 1);
    }
    static int16_t fixed(float v) { return static_cast<int16_t>(std::lround(v / kPositionUnit)); }

    /// Share of the sky seen from a surface; light from the road counts a third.
    static float openness(const RayTree& rays, const std::vector<V3>& sky, V3 p, V3 n) {
        const V3 ref = std::fabs(n.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0};
        const V3 u = normalize(cross(ref, n)), v = cross(n, u);
        const V3 from = p + 0.012f * n;
        float sum = 0;
        for (const V3 d : sky) {
            const V3 w = d.x * u + d.y * n + d.z * v;
            float reach = 1.6f, light = 1.0f;
            if (w.y < -1e-3f) {
                const float ground = from.y / -w.y;
                if (ground < reach) { reach = std::max(ground, 0.001f); light = 0.35f; }
            }
            if (!rays.hit(from, w, reach)) sum += light;
        }
        return sum / static_cast<float>(sky.size());
    }

    std::vector<Surface>  surfaces_;
    std::vector<Corner>   corners_;
    std::vector<uint32_t> indices_;
};

} // namespace miles::view::build

#endif // MILES_TOOLS_VIEW_ASSEMBLY_HPP
