#ifndef MILES_VIEW_MATH_HPP
#define MILES_VIEW_MATH_HPP

/**
 * @file math.hpp
 * @brief Small vectors and matrices for the 3D view.
 *
 * Scene frame, right-handed, in metres: x forward, y UP, z to the right. A road
 * point (x, y) of the vehicle frame in types.hpp is (x, 0, y) here.
 */

#include <algorithm>
#include <cmath>

namespace miles::view {

constexpr float kPi = 3.14159265f;

struct V2 { float x = 0, y = 0; };
struct V3 { float x = 0, y = 0, z = 0; };
struct V4 { float x = 0, y = 0, z = 0, w = 0; };

inline V2 operator+(V2 a, V2 b)     { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b)     { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(float k, V2 a)  { return {k * a.x, k * a.y}; }
inline float dot(V2 a, V2 b)        { return a.x * b.x + a.y * b.y; }
inline float length2(V2 a)          { return std::sqrt(dot(a, a)); }

inline V3 operator+(V3 a, V3 b)     { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b)     { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator-(V3 a)           { return {-a.x, -a.y, -a.z}; }
inline V3 operator*(float k, V3 a)  { return {k * a.x, k * a.y, k * a.z}; }
inline float dot(V3 a, V3 b)        { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b)         { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V3 a)           { return std::sqrt(dot(a, a)); }
inline V3 normalize(V3 a)           { const float n = length(a); return n > 1e-12f ? (1.0f / n) * a : V3{0, 1, 0}; }

inline float clamp(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }
inline float mix(float a, float b, float t)     { return a + (b - a) * t; }
inline V3    mix(V3 a, V3 b, float t)           { return a + t * (b - a); }
inline float smoothstep(float a, float b, float x) {
    const float t = clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
/// Share of a gap that closes within `dt` for a filter with time constant `tau`.
inline float approach(float dt, float tau) { return 1.0f - std::exp(-dt / tau); }

/// Column-major 4 x 4 matrix, as OpenGL expects it.
struct M4 {
    float m[16] = {1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1};
    float&       at(int row, int col)       { return m[col * 4 + row]; }
    const float& at(int row, int col) const { return m[col * 4 + row]; }
};

inline M4 operator*(const M4& a, const M4& b) {
    M4 r;
    for (int c = 0; c < 4; ++c)
        for (int k = 0; k < 4; ++k)
            r.at(k, c) = a.at(k, 0) * b.at(0, c) + a.at(k, 1) * b.at(1, c) + a.at(k, 2) * b.at(2, c) + a.at(k, 3) * b.at(3, c);
    return r;
}
inline V4 operator*(const M4& a, V4 v) {
    const auto row = [&](int k) { return a.at(k, 0) * v.x + a.at(k, 1) * v.y + a.at(k, 2) * v.z + a.at(k, 3) * v.w; };
    return {row(0), row(1), row(2), row(3)};
}
inline V3 transformPoint(const M4& a, V3 p) { const V4 v = a * V4{p.x, p.y, p.z, 1}; return {v.x, v.y, v.z}; }

inline M4 translation(V3 t) { M4 r; r.at(0, 3) = t.x; r.at(1, 3) = t.y; r.at(2, 3) = t.z; return r; }
inline M4 scaling(V3 s)     { M4 r; r.at(0, 0) = s.x; r.at(1, 1) = s.y; r.at(2, 2) = s.z; return r; }
/// Turns x towards y (nose up for a model that looks along x).
inline M4 rotationZ(float a) {
    M4 r;
    const float c = std::cos(a), s = std::sin(a);
    r.at(0, 0) = c; r.at(0, 1) = -s; r.at(1, 0) = s; r.at(1, 1) = c;
    return r;
}
/// Heading: turns x towards z, clockwise seen from above.
inline M4 rotationHeading(float a) {
    M4 r;
    const float c = std::cos(a), s = std::sin(a);
    r.at(0, 0) = c; r.at(0, 2) = -s; r.at(2, 0) = s; r.at(2, 2) = c;
    return r;
}
/// Lean: turns y towards z (to the right).
inline M4 rotationLean(float a) {
    M4 r;
    const float c = std::cos(a), s = std::sin(a);
    r.at(1, 1) = c; r.at(1, 2) = -s; r.at(2, 1) = s; r.at(2, 2) = c;
    return r;
}

inline M4 lookAt(V3 eye, V3 target) {
    const V3 f = normalize(target - eye), r = normalize(cross(f, {0, 1, 0})), u = cross(r, f);
    M4 m;
    const V3 rows[3] = {r, u, -f};
    for (int k = 0; k < 3; ++k) {
        m.at(k, 0) = rows[k].x; m.at(k, 1) = rows[k].y; m.at(k, 2) = rows[k].z;
        m.at(k, 3) = -dot(rows[k], eye);
    }
    return m;
}

/// `half_w`, `half_h`: tangents of the half opening angles.
inline M4 perspective(float half_w, float half_h, float near, float far) {
    M4 m;
    m.at(0, 0) = 1.0f / half_w;
    m.at(1, 1) = 1.0f / half_h;
    m.at(2, 2) = -(far + near) / (far - near);
    m.at(2, 3) = -2.0f * far * near / (far - near);
    m.at(3, 2) = -1.0f;
    m.at(3, 3) = 0.0f;
    return m;
}

/// 0xRRGGBB to 0..1 without changing the encoding.
constexpr V3 rgb(unsigned hex) {
    return {static_cast<float>((hex >> 16) & 255u) / 255.0f, static_cast<float>((hex >> 8) & 255u) / 255.0f,
            static_cast<float>(hex & 255u) / 255.0f};
}
/// 0xRRGGBB (sRGB) to linear light.
inline V3 linear(unsigned hex, float k = 1.0f) {
    const V3 c = rgb(hex);
    return {k * std::pow(c.x, 2.2f), k * std::pow(c.y, 2.2f), k * std::pow(c.z, 2.2f)};
}

} // namespace miles::view

#endif // MILES_VIEW_MATH_HPP
