#ifndef ADAS_RENDER_WORLD_MESH_HPP
#define ADAS_RENDER_WORLD_MESH_HPP

/**
 * @file Mesh.hpp
 * @brief Vertex format, CPU-side mesh builder and GPU buffers of the 3D world.
 *
 * Every mesh is modelled in the same right-handed local frame:
 *
 *   x = forward (along s)   y = up   z = right (along d)
 *
 * so scenery can be written directly in road coordinates and the vertex shader
 * bends it along the road, while vehicles use the same frame with a matrix.
 */

#include "core/TypeDefs.hpp"
#include "render/GlUtil.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace adas::render::world {

constexpr float32 kPi = 3.14159265f;

// ─── Vertex ────────────────────────────────────────────────────────────────

/// What the fragment shader does with a surface. Mirrored in Shaders.hpp.
enum class Material : uint8 {
    MATTE     = 0,
    PAINT     = 1,    ///< Vehicle body: takes the instance colour
    GLASS     = 2,    ///< Dark glazing with sky reflection
    LAMP      = 3,    ///< Lights up; `a` selects the LampSlot
    FACADE    = 4,    ///< Procedural windows; uv in window cells, a = style, b = seed
    PAVEMENT  = 5,    ///< Paving slabs in road coordinates
    LUMINAIRE = 6,    ///< Street lamp head, on when it is dark
    SIGN      = 7,    ///< Speed-limit face; uv across the disc
    CLOTH     = 8     ///< Second instance colour (clothing, livery stripe)
};

/// Which component of the instance's lamp vector drives a LAMP surface.
enum class LampSlot : uint8 {
    HEAD = 0, TAIL = 1, INDICATOR_LEFT = 2, INDICATOR_RIGHT = 3,
    SIGNAL_RED = 4, SIGNAL_YELLOW = 5, SIGNAL_GREEN = 6, INTERIOR = 7
};

struct Vertex {
    float32 pos[3];
    sint8   normal[4];
    uint8   color[4];      ///< sRGB; alpha = ambient occlusion
    float32 uv[2];
    uint8   material[4];   ///< Material, a, b, gloss
};
static_assert(sizeof(Vertex) == 32, "Vertex layout is shared with glVertexAttribPointer");

using Rgb = std::array<uint8, 3>;

constexpr Rgb rgb(uint32 hex) {
    return { static_cast<uint8>(hex >> 16), static_cast<uint8>(hex >> 8), static_cast<uint8>(hex) };
}

inline Rgb scaled(Rgb c, float32 k) {
    for (auto& v : c) v = static_cast<uint8>(std::clamp(static_cast<float32>(v) * k, 0.0f, 255.0f));
    return c;
}

inline Rgb mixed(Rgb a, const Rgb& b, float32 t) {
    for (size_t i = 0; i < 3; ++i) {
        a[i] = static_cast<uint8>(static_cast<float32>(a[i]) + (static_cast<float32>(b[i]) - static_cast<float32>(a[i])) * t);
    }
    return a;
}

// ─── Deterministic randomness ──────────────────────────────────────────────

inline uint32 hash32(uint32 x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

/// Small counter-based generator: the same key always yields the same sequence.
class Random {
public:
    explicit Random(uint32 key) : state_(hash32(key ^ 0x9e3779b9u)) {}
    uint32  next()                           { state_ += 0x9e3779b9u; return hash32(state_); }
    float32 unit()                           { return static_cast<float32>(next() >> 8) / 16777216.0f; }
    float32 range(float32 lo, float32 hi)    { return lo + (hi - lo) * unit(); }
    int     index(int n)                     { return static_cast<int>(next() % static_cast<uint32>(n)); }
    boolean chance(float32 p)                { return unit() < p; }

private:
    uint32 state_;
};

// ─── CPU-side builder ──────────────────────────────────────────────────────

class MeshBuilder {
public:
    std::vector<Vertex> vertices;
    std::vector<uint32> indices;

    // ─── State applied to everything added next ────────────────────────
    MeshBuilder& color(const Rgb& c)                 { color_ = c; return *this; }
    /// Ambient occlusion as a ramp over local height: `bottom` at y0, `top` at y1.
    MeshBuilder& ao(float32 bottom, float32 top, float32 y0, float32 y1) { ao_ = { bottom, top, y0, y1 }; return *this; }
    MeshBuilder& noAo()                              { return ao(1.0f, 1.0f, 0.0f, 1.0f); }
    MeshBuilder& transform(const glm::mat4& m)       { transform_ = m; return *this; }
    MeshBuilder& material(Material m, uint8 a = 0, uint8 b = 0, float32 gloss = 0.0f) {
        material_ = { static_cast<uint8>(m), a, b, static_cast<uint8>(std::clamp(gloss, 0.0f, 1.0f) * 255.0f) };
        return *this;
    }
    MeshBuilder& lamp(LampSlot slot)                 { return material(Material::LAMP, static_cast<uint8>(slot), 0, 0.6f); }
    MeshBuilder& matte(const Rgb& c, float32 gloss = 0.0f) { return color(c).material(Material::MATTE, 0, 0, gloss); }

    // ─── Primitives (counter-clockwise seen from outside) ──────────────
    uint32 vertex(const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv = {}) {
        const glm::vec3 wp = glm::vec3(transform_ * glm::vec4(p, 1.0f));
        const glm::vec3 wn = glm::normalize(glm::mat3(transform_) * n);
        Vertex v{};
        for (int i = 0; i < 3; ++i) {
            v.pos[i]    = wp[i];
            v.normal[i] = static_cast<sint8>(std::lround(wn[i] * 127.0f));
            v.color[i]  = color_[static_cast<size_t>(i)];
        }
        const float32 up = std::clamp((p.y - ao_.z) / std::max(ao_.w - ao_.z, 1e-4f), 0.0f, 1.0f);
        v.color[3] = static_cast<uint8>(std::clamp(ao_.x + (ao_.y - ao_.x) * up, 0.0f, 1.0f) * 255.0f);
        v.uv[0] = uv.x;
        v.uv[1] = uv.y;
        for (size_t i = 0; i < 4; ++i) v.material[i] = material_[i];
        vertices.push_back(v);
        return static_cast<uint32>(vertices.size() - 1);
    }

    void triangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
        const glm::vec3 n = glm::cross(b - a, c - a);
        if (glm::dot(n, n) < 1e-12f) return;
        const uint32 i = vertex(a, n);
        vertex(b, n);
        vertex(c, n);
        indices.insert(indices.end(), { i, i + 1, i + 2 });
    }

    /// a, b along the lower edge, c, d along the upper one.
    void quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d,
              const glm::vec2& uv0 = { 0.0f, 0.0f }, const glm::vec2& uv1 = { 1.0f, 1.0f }) {
        const glm::vec3 n = glm::cross(c - a, d - b);
        if (glm::dot(n, n) < 1e-12f) return;
        const uint32 i = vertex(a, n, { uv0.x, uv0.y });
        vertex(b, n, { uv1.x, uv0.y });
        vertex(c, n, { uv1.x, uv1.y });
        vertex(d, n, { uv0.x, uv1.y });
        indices.insert(indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 });
    }

    void box(const glm::vec3& lo, const glm::vec3& hi, boolean bottom = false) {
        const auto p = [&](int x, int y, int z) {
            return glm::vec3(x ? hi.x : lo.x, y ? hi.y : lo.y, z ? hi.z : lo.z);
        };
        quad(p(1,0,1), p(1,0,0), p(1,1,0), p(1,1,1));   // +x
        quad(p(0,0,0), p(0,0,1), p(0,1,1), p(0,1,0));   // -x
        quad(p(0,0,1), p(1,0,1), p(1,1,1), p(0,1,1));   // +z
        quad(p(1,0,0), p(0,0,0), p(0,1,0), p(1,1,0));   // -z
        quad(p(0,1,1), p(1,1,1), p(1,1,0), p(0,1,0));   // +y
        if (bottom) quad(p(0,0,0), p(1,0,0), p(1,0,1), p(0,0,1));
    }

    /// Box whose twelve edges are cut at 45 degrees: catches the light like the car kit does.
    void bevelBox(const glm::vec3& lo, const glm::vec3& hi, float32 bevel) {
        const glm::vec3 c = 0.5f * (lo + hi);
        const glm::vec3 h = 0.5f * (hi - lo);
        const float32   b = std::min({ bevel, h.x * 0.9f, h.y * 0.9f, h.z * 0.9f });
        const auto face = [&](const glm::vec3& n, std::initializer_list<glm::vec3> pts) {
            const uint32 first = static_cast<uint32>(vertices.size());
            for (const auto& p : pts) vertex(c + p, n);
            // Orient by the known outward normal instead of by argument order.
            const auto at = [&](uint32 k) { return glm::vec3(*(pts.begin() + k)); };
            const boolean ccw = glm::dot(glm::cross(at(1) - at(0), at(2) - at(0)), n) > 0.0f;
            for (uint32 k = 1; k + 1 < pts.size(); ++k) {
                indices.insert(indices.end(), { first, first + (ccw ? k : k + 1), first + (ccw ? k + 1 : k) });
            }
        };
        const glm::vec3 i = h - glm::vec3(b);
        for (const float32 s : { -1.0f, 1.0f }) {
            face({ s, 0, 0 }, { { s*h.x,-i.y,-i.z }, { s*h.x,i.y,-i.z }, { s*h.x,i.y,i.z }, { s*h.x,-i.y,i.z } });
            face({ 0, s, 0 }, { { -i.x,s*h.y,-i.z }, { i.x,s*h.y,-i.z }, { i.x,s*h.y,i.z }, { -i.x,s*h.y,i.z } });
            face({ 0, 0, s }, { { -i.x,-i.y,s*h.z }, { i.x,-i.y,s*h.z }, { i.x,i.y,s*h.z }, { -i.x,i.y,s*h.z } });
            for (const float32 t : { -1.0f, 1.0f }) {
                face({ s, t, 0 }, { { s*h.x,t*i.y,-i.z }, { s*i.x,t*h.y,-i.z }, { s*i.x,t*h.y,i.z }, { s*h.x,t*i.y,i.z } });
                face({ s, 0, t }, { { s*h.x,-i.y,t*i.z }, { s*i.x,-i.y,t*h.z }, { s*i.x,i.y,t*h.z }, { s*h.x,i.y,t*i.z } });
                face({ 0, s, t }, { { -i.x,s*h.y,t*i.z }, { -i.x,s*i.y,t*h.z }, { i.x,s*i.y,t*h.z }, { i.x,s*h.y,t*i.z } });
                for (const float32 u : { -1.0f, 1.0f }) {
                    face({ s, t, u }, { { s*h.x,t*i.y,u*i.z }, { s*i.x,t*h.y,u*i.z }, { s*i.x,t*i.y,u*h.z } });
                }
            }
        }
    }

    /**
     * Side profile (convex, counter-clockwise in x/y seen from the right-hand side)
     * extruded across the width, with the two outer edges bevelled.
     */
    void extrude(const std::vector<glm::vec2>& profile, float32 half_width, float32 bevel) {
        glm::vec2 centre(0.0f);
        for (const auto& p : profile) centre += p;
        centre /= static_cast<float32>(profile.size());
        std::vector<glm::vec2> inner;
        for (const auto& p : profile) {
            const glm::vec2 to = centre - p;
            inner.push_back(p + glm::normalize(to) * std::min(bevel * 1.2f, 0.5f * glm::length(to)));
        }
        const float32 z0 = half_width - bevel;
        const size_t  n  = profile.size();
        for (size_t k = 0; k < n; ++k) {
            const glm::vec2 a = profile[k],  b = profile[(k + 1) % n];
            const glm::vec2 c = inner[k],    d = inner[(k + 1) % n];
            quad({ b, z0 }, { a, z0 }, { a, -z0 }, { b, -z0 });
            quad({ d, half_width }, { c, half_width }, { a, z0 }, { b, z0 });
            quad({ b, -z0 }, { a, -z0 }, { c, -half_width }, { d, -half_width });
        }
        for (size_t k = 1; k + 1 < n; ++k) {
            triangle({ inner[0], half_width }, { inner[k], half_width }, { inner[k + 1], half_width });
            triangle({ inner[0], -half_width }, { inner[k + 1], -half_width }, { inner[k], -half_width });
        }
    }

    /// Tapered cylinder from p to q with smooth sides and optional flat caps.
    void cylinder(const glm::vec3& p, const glm::vec3& q, float32 rp, float32 rq, int segments,
                  boolean caps = true, boolean flat = false) {
        const glm::vec3 axis = glm::normalize(q - p);
        const glm::vec3 ref  = std::abs(axis.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
        const glm::vec3 u    = glm::normalize(glm::cross(ref, axis));
        const glm::vec3 v    = glm::cross(axis, u);
        const auto dir = [&](float32 k) {
            const float32 a = 2.0f * kPi * k / static_cast<float32>(segments);
            return std::cos(a) * u + std::sin(a) * v;
        };
        for (int k = 0; k < segments; ++k) {
            const glm::vec3 d0 = dir(static_cast<float32>(k)), d1 = dir(static_cast<float32>(k + 1));
            if (flat) {
                quad(p + d0 * rp, p + d1 * rp, q + d1 * rq, q + d0 * rq);
            } else {
                const uint32 i = vertex(p + d0 * rp, d0);
                vertex(p + d1 * rp, d1);
                vertex(q + d1 * rq, d1);
                vertex(q + d0 * rq, d0);
                indices.insert(indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 });
            }
            if (caps) {
                if (rq > 0.0f) triangle(q, q + d0 * rq, q + d1 * rq);
                if (rp > 0.0f) triangle(p, p + d1 * rp, p + d0 * rp);
            }
        }
    }

    /// Low-poly ellipsoid; `jitter` pushes the corners around for foliage and rocks.
    void blob(const glm::vec3& centre, const glm::vec3& radius, int rings, int segments,
              float32 jitter = 0.0f, uint32 seed = 1, boolean flat = true) {
        std::vector<glm::vec3> p;
        const auto at = [&](int r, int s) -> glm::vec3& {
            return p[static_cast<size_t>(r * segments + (s % segments))];
        };
        Random random(seed);
        for (int r = 0; r <= rings; ++r) {
            const float32 a = kPi * static_cast<float32>(r) / static_cast<float32>(rings);
            for (int s = 0; s < segments; ++s) {
                // Every other ring is turned by half a segment: triangles instead of a visible grid.
                const float32 b = 2.0f * kPi * (static_cast<float32>(s) + 0.5f * static_cast<float32>(r % 2)) / static_cast<float32>(segments);
                const boolean pole = r == 0 || r == rings;
                const float32 k = pole ? 1.0f : 1.0f + jitter * (2.0f * random.unit() - 1.0f);
                p.push_back(k * glm::vec3(std::sin(a) * std::cos(b), -std::cos(a), std::sin(a) * std::sin(b)));
            }
        }
        const auto tri = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
            const glm::vec3 wa = centre + a * radius, wb = centre + b * radius, wc = centre + c * radius;
            glm::vec3 n = glm::cross(wb - wa, wc - wa);
            if (glm::dot(n, n) < 1e-12f) return;
            const boolean out = glm::dot(n, a + b + c) > 0.0f;
            if (!out) n = -n;
            const uint32 i = vertex(wa, flat ? n : a / radius);
            vertex(wb, flat ? n : b / radius);
            vertex(wc, flat ? n : c / radius);
            indices.insert(indices.end(), { i, i + (out ? 1u : 2u), i + (out ? 2u : 1u) });
        };
        for (int r = 0; r < rings; ++r) {
            for (int s = 0; s < segments; ++s) {
                const int o = r % 2;
                tri(at(r, s), at(r, s + 1), at(r + 1, s + o));
                tri(at(r + 1, s + 1), at(r + 1, s), at(r, s + 1 - o));
            }
        }
    }

    /// Merges identical vertices; imported triangle soup shrinks to about a third.
    void weld() {
        std::unordered_map<std::string_view, uint32> known;
        std::vector<uint32> remap(vertices.size());
        std::vector<Vertex> unique;
        known.reserve(vertices.size());
        unique.reserve(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const std::string_view key(reinterpret_cast<const char*>(&vertices[i]), sizeof(Vertex));
            const auto [it, added] = known.emplace(key, static_cast<uint32>(unique.size()));
            if (added) unique.push_back(vertices[i]);
            remap[i] = it->second;
        }
        known.clear();
        for (auto& i : indices) i = remap[i];
        vertices = std::move(unique);
    }

private:
    glm::mat4 transform_{ 1.0f };
    Rgb       color_ = { 255, 255, 255 };
    glm::vec4 ao_{ 1.0f, 1.0f, 0.0f, 1.0f };
    std::array<uint8, 4> material_{};
};

// ─── GPU objects ───────────────────────────────────────────────────────────

/// Per-instance data of the object shader.
struct Instance {
    glm::vec4 row0, row1, row2;      ///< Upper three rows of the local → scene matrix
    glm::vec4 paint;                 ///< Linear RGB, w = road position (s relative to the ego)
    glm::vec4 cloth;                 ///< Linear RGB, w = d
    glm::vec4 lamps0;                ///< Head, tail, indicator left, indicator right
    glm::vec4 lamps1;                ///< Signal red, yellow, green, interior
    glm::vec4 view;                  ///< x = visibility: 1 solid .. 0 gone
};

/// Vertex array with its buffers. Move-only owner of the GL names.
class GpuMesh {
public:
    GpuMesh() = default;
    ~GpuMesh() { release(); }
    GpuMesh(const GpuMesh&) = delete;
    GpuMesh& operator=(const GpuMesh&) = delete;
    GpuMesh(GpuMesh&& o) noexcept { swap(o); }
    GpuMesh& operator=(GpuMesh&& o) noexcept { swap(o); return *this; }

    void upload(const MeshBuilder& mesh) {
        if (!vao_) {
            glGenVertexArrays(1, &vao_);
            glGenBuffers(1, &vbo_);
            glGenBuffers(1, &ibo_);
        }
        count_ = static_cast<GLsizei>(mesh.indices.size());
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(Vertex)), mesh.vertices.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(uint32)), mesh.indices.data(), GL_STATIC_DRAW);
        const auto at = [](size_t offset) { return reinterpret_cast<const void*>(offset); };
        glVertexAttribPointer(0, 3, GL_FLOAT,         GL_FALSE, sizeof(Vertex), at(offsetof(Vertex, pos)));
        glVertexAttribPointer(1, 3, GL_BYTE,          GL_TRUE,  sizeof(Vertex), at(offsetof(Vertex, normal)));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE,  sizeof(Vertex), at(offsetof(Vertex, color)));
        glVertexAttribPointer(3, 2, GL_FLOAT,         GL_FALSE, sizeof(Vertex), at(offsetof(Vertex, uv)));
        glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(Vertex), at(offsetof(Vertex, material)));
        for (GLuint a = 0; a < 5; ++a) glEnableVertexAttribArray(a);
        glBindVertexArray(0);
    }

    void draw(size_t first_index = 0, size_t index_count = 0) const {
        if (!vao_ || count_ == 0) return;
        glBindVertexArray(vao_);
        glDrawElements(GL_TRIANGLES, index_count ? static_cast<GLsizei>(index_count) : count_, GL_UNSIGNED_INT,
                       reinterpret_cast<const void*>(first_index * sizeof(uint32)));
    }

    /// Draws `n` instances starting at `first` of the given buffer (GL 3.3 has no base instance).
    void drawInstanced(GLuint buffer, size_t first, size_t n) const {
        if (!vao_ || n == 0 || count_ == 0) return;
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        for (GLuint k = 0; k < sizeof(Instance) / sizeof(glm::vec4); ++k) {
            glEnableVertexAttribArray(5 + k);
            glVertexAttribPointer(5 + k, 4, GL_FLOAT, GL_FALSE, sizeof(Instance),
                                  reinterpret_cast<const void*>(first * sizeof(Instance) + k * sizeof(glm::vec4)));
            glVertexAttribDivisor(5 + k, 1);
        }
        glDrawElementsInstanced(GL_TRIANGLES, count_, GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(n));
    }

    void release() {
        if (vao_) glDeleteVertexArrays(1, &vao_);
        if (vbo_) glDeleteBuffers(1, &vbo_);
        if (ibo_) glDeleteBuffers(1, &ibo_);
        vao_ = vbo_ = ibo_ = 0;
        count_ = 0;
    }

    boolean empty() const { return count_ == 0; }

private:
    void swap(GpuMesh& o) {
        std::swap(vao_, o.vao_);
        std::swap(vbo_, o.vbo_);
        std::swap(ibo_, o.ibo_);
        std::swap(count_, o.count_);
    }

    GLuint  vao_ = 0, vbo_ = 0, ibo_ = 0;
    GLsizei count_ = 0;
};

/// Vertex array plus one buffer that is refilled every frame (instances, sprites, ribbons).
class StreamBuffer {
public:
    StreamBuffer() = default;
    ~StreamBuffer() {
        if (vao_) glDeleteVertexArrays(1, &vao_);
        if (vbo_) glDeleteBuffers(1, &vbo_);
    }
    StreamBuffer(const StreamBuffer&) = delete;
    StreamBuffer& operator=(const StreamBuffer&) = delete;

    /// `floats` lists the component count of each float attribute, in order.
    void create(std::initializer_list<int> floats, GLuint divisor) {
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &vbo_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        int stride = 0;
        for (const int n : floats) stride += n * static_cast<int>(sizeof(float32));
        size_t offset = 0;
        GLuint slot   = 0;
        for (const int n : floats) {
            glEnableVertexAttribArray(slot);
            glVertexAttribPointer(slot, n, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offset));
            glVertexAttribDivisor(slot, divisor);
            offset += static_cast<size_t>(n) * sizeof(float32);
            ++slot;
        }
        glBindVertexArray(0);
    }
    void createRaw() { glGenBuffers(1, &vbo_); }

    template <typename T>
    void fill(const std::vector<T>& data) {
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data.size() * sizeof(T)), data.data(), GL_STREAM_DRAW);
    }
    void bind() const { glBindVertexArray(vao_); }
    GLuint buffer() const { return vbo_; }

private:
    GLuint vao_ = 0, vbo_ = 0;
};

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_MESH_HPP
