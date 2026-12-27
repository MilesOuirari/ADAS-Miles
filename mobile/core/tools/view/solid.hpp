#ifndef MILES_TOOLS_VIEW_SOLID_HPP
#define MILES_TOOLS_VIEW_SOLID_HPP

/**
 * @file solid.hpp
 * @brief Modelling with distance fields: a shape is a function that is negative
 *        inside. Fields are easy to round, blend and cut; the mesh is taken from
 *        the finished field, which also supplies exact normals.
 */

#include "../../src/view/math.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <queue>
#include <unordered_map>
#include <vector>

namespace miles::view::build {

using Field = std::function<float(V3)>;

// ─── Fields ────────────────────────────────────────────────────────────────

/// Union and intersection with a fillet of about radius k.
inline float smin(float a, float b, float k) {
    const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}
inline float smax(float a, float b, float k) { return -smin(-a, -b, k); }

inline float box(V3 p, V3 centre, V3 half, float round) {
    const V3 q{std::fabs(p.x - centre.x) - half.x + round, std::fabs(p.y - centre.y) - half.y + round,
               std::fabs(p.z - centre.z) - half.z + round};
    const V3 o{std::max(q.x, 0.0f), std::max(q.y, 0.0f), std::max(q.z, 0.0f)};
    return length(o) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f) - round;
}
/// Rounded cone between two balls.
inline float limb(V3 p, V3 a, V3 b, float ra, float rb) {
    const V3 ab = b - a;
    const float h = clamp(dot(p - a, ab) / dot(ab, ab), 0.0f, 1.0f);
    return length(p - (a + h * ab)) - mix(ra, rb, h);
}
inline float ellipsoid(V3 p, V3 c, V3 r) {
    const V3 q = p - c;
    const float k0 = length(V3{q.x / r.x, q.y / r.y, q.z / r.z});
    const float k1 = length(V3{q.x / (r.x * r.x), q.y / (r.y * r.y), q.z / (r.z * r.z)});
    return k1 > 1e-6f ? k0 * (k0 - 1.0f) / k1 : -std::min(r.x, std::min(r.y, r.z));
}

/// Smooth curve through points with increasing x; never overshoots between them.
class Curve {
public:
    Curve(std::initializer_list<V2> points) : p_(points), m_(points.size()) {
        const size_t n = p_.size();
        std::vector<float> d(n);
        for (size_t i = 0; i + 1 < n; ++i) d[i] = (p_[i + 1].y - p_[i].y) / (p_[i + 1].x - p_[i].x);
        m_[0] = d[0];
        m_[n - 1] = d[n - 2];
        for (size_t i = 1; i + 1 < n; ++i) {
            const float h0 = p_[i].x - p_[i - 1].x, h1 = p_[i + 1].x - p_[i].x;
            m_[i] = d[i - 1] * d[i] <= 0 ? 0.0f : 3.0f * (h0 + h1) / ((2 * h1 + h0) / d[i - 1] + (h1 + 2 * h0) / d[i]);
        }
    }
    float operator()(float x) const {
        if (x <= p_.front().x) return p_.front().y + m_.front() * (x - p_.front().x);
        if (x >= p_.back().x)  return p_.back().y + m_.back() * (x - p_.back().x);
        size_t i = 0;
        while (x > p_[i + 1].x) ++i;
        const float h = p_[i + 1].x - p_[i].x, t = (x - p_[i].x) / h, t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * p_[i].y + (t3 - 2 * t2 + t) * h * m_[i] + (3 * t2 - 2 * t3) * p_[i + 1].y + (t3 - t2) * h * m_[i + 1];
    }
private:
    std::vector<V2>    p_;
    std::vector<float> m_;
};

inline V3 gradient(const Field& f, V3 p, float e = 0.002f) {
    return {f({p.x + e, p.y, p.z}) - f({p.x - e, p.y, p.z}), f({p.x, p.y + e, p.z}) - f({p.x, p.y - e, p.z}),
            f({p.x, p.y, p.z + e}) - f({p.x, p.y, p.z - e})};
}
inline V3 toSurface(const Field& f, V3 p, float limit, int steps) {
    for (int i = 0; i < steps; ++i) {
        const V3 g = (1.0f / 0.004f) * gradient(f, p);
        const float gg = dot(g, g);
        if (gg < 1e-6f) break;
        V3 d = (-f(p) / gg) * g;
        const float n = length(d);
        if (n > limit) d = (limit / n) * d;
        p = p + d;
    }
    return p;
}

// ─── Mesh ──────────────────────────────────────────────────────────────────

using Tri = std::array<uint32_t, 3>;

struct Solid {
    std::vector<V3>  p;
    std::vector<Tri> t;
    std::vector<int> s;          ///< Surface number of each triangle
};

/// Mesh of the field's zero surface on a grid (surface nets), moved exactly onto it.
inline Solid extract(const Field& f, V3 lo, V3 hi, float cell) {
    const int nx = static_cast<int>(std::ceil((hi.x - lo.x) / cell)) + 1, ny = static_cast<int>(std::ceil((hi.y - lo.y) / cell)) + 1,
              nz = static_cast<int>(std::ceil((hi.z - lo.z) / cell)) + 1;
    const auto id = [&](int i, int j, int k) { return static_cast<size_t>((k * ny + j) * nx + i); };
    const auto at = [&](int i, int j, int k) {
        return lo + cell * V3{static_cast<float>(i), static_cast<float>(j), static_cast<float>(k)};
    };
    std::vector<float> v(static_cast<size_t>(nx) * static_cast<size_t>(ny) * static_cast<size_t>(nz));
    for (int k = 0; k < nz; ++k) for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) v[id(i, j, k)] = f(at(i, j, k));

    Solid m;
    std::vector<uint32_t> vertex(v.size(), UINT32_MAX);
    for (int k = 0; k + 1 < nz; ++k) for (int j = 0; j + 1 < ny; ++j) for (int i = 0; i + 1 < nx; ++i) {
        V3 sum;
        int n = 0;
        const auto edge = [&](int a, int b, int c, int d, int e, int g) {
            const float p = v[id(i + a, j + b, k + c)], q = v[id(i + d, j + e, k + g)];
            if ((p < 0) == (q < 0)) return;
            sum = sum + mix(at(i + a, j + b, k + c), at(i + d, j + e, k + g), p / (p - q));
            ++n;
        };
        for (int a = 0; a < 2; ++a) for (int b = 0; b < 2; ++b) {
            edge(0, a, b, 1, a, b);
            edge(a, 0, b, a, 1, b);
            edge(a, b, 0, a, b, 1);
        }
        if (!n) continue;
        vertex[id(i, j, k)] = static_cast<uint32_t>(m.p.size());
        m.p.push_back(toSurface(f, (1.0f / static_cast<float>(n)) * sum, 0.7f * cell, 6));
    }
    const auto quad = [&](size_t a, size_t b, size_t c, size_t d, bool flip) {
        uint32_t q[4] = {vertex[a], vertex[b], vertex[c], vertex[d]};
        if (flip) std::swap(q[1], q[3]);
        if (length(m.p[q[0]] - m.p[q[2]]) < length(m.p[q[1]] - m.p[q[3]])) {
            m.t.push_back({q[0], q[1], q[2]});
            m.t.push_back({q[0], q[2], q[3]});
        } else {
            m.t.push_back({q[1], q[2], q[3]});
            m.t.push_back({q[1], q[3], q[0]});
        }
    };
    for (int k = 1; k + 1 < nz; ++k) for (int j = 1; j + 1 < ny; ++j) for (int i = 1; i + 1 < nx; ++i) {
        const bool in = v[id(i, j, k)] < 0;
        if (in != (v[id(i + 1, j, k)] < 0)) quad(id(i, j - 1, k - 1), id(i, j, k - 1), id(i, j, k), id(i, j - 1, k), !in);
        if (in != (v[id(i, j + 1, k)] < 0)) quad(id(i - 1, j, k - 1), id(i - 1, j, k), id(i, j, k), id(i, j, k - 1), !in);
        if (in != (v[id(i, j, k + 1)] < 0)) quad(id(i - 1, j - 1, k), id(i, j - 1, k), id(i, j, k), id(i - 1, j, k), !in);
    }
    m.s.assign(m.t.size(), 0);
    return m;
}

/// Splits triangles along g = 0 and gives everything with g < 0 the surface number `inside`.
inline void cut(Solid& m, const Field& shape, const Field& g, int inside) {
    std::vector<float> v(m.p.size());
    for (size_t i = 0; i < m.p.size(); ++i) { v[i] = g(m.p[i]); if (std::fabs(v[i]) < 0.0015f) v[i] = 0; }
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> split;
    const auto on = [&](uint32_t a, uint32_t b) {
        const auto key = std::minmax(a, b);
        const auto known = split.find(key);
        if (known != split.end()) return known->second;
        V3 p = m.p[key.first], q = m.p[key.second];
        const bool below = v[key.first] < 0;
        for (int i = 0; i < 14; ++i) {
            const V3 c = mix(p, q, 0.5f);
            ((g(c) < 0) == below ? p : q) = c;
        }
        const uint32_t n = static_cast<uint32_t>(m.p.size());
        m.p.push_back(toSurface(shape, mix(p, q, 0.5f), 0.01f, 2));
        v.push_back(0);
        split.emplace(key, n);
        return n;
    };
    std::vector<Tri> t;
    std::vector<int> s;
    const auto add = [&](uint32_t a, uint32_t b, uint32_t c, int surface) {
        if (a == b || b == c || a == c) return;
        t.push_back({a, b, c});
        s.push_back(surface);
    };
    for (size_t i = 0; i < m.t.size(); ++i) {
        const Tri q = m.t[i];
        const int old = m.s[i];
        int neg = 0, pos = 0;
        for (const uint32_t k : q) { neg += v[k] < 0; pos += v[k] > 0; }
        if (!neg || !pos) { add(q[0], q[1], q[2], neg ? inside : old); continue; }
        // Turn the triangle so that corner a is the only one on its side.
        int r = 0;
        const auto sign = [&](int k) { const float x = v[q[static_cast<size_t>(k % 3)]]; return x < 0 ? -1 : x > 0 ? 1 : 0; };
        while (!(sign(r) != 0 && sign(r) != sign(r + 1) && sign(r) != sign(r + 2))) ++r;
        const uint32_t a = q[static_cast<size_t>(r % 3)], b = q[static_cast<size_t>((r + 1) % 3)], c = q[static_cast<size_t>((r + 2) % 3)];
        const uint32_t ab = v[b] == 0 ? b : on(a, b), ca = v[c] == 0 ? c : on(a, c);
        const int mine = v[a] < 0 ? inside : old, others = v[a] < 0 ? old : inside;
        add(a, ab, ca, mine);
        add(ab, b, c, others);
        add(ab, c, ca, others);
    }
    m.t = std::move(t);
    m.s = std::move(s);
}

/// Removes all triangles of one surface number.
inline void drop(Solid& m, int surface) {
    size_t n = 0;
    for (size_t i = 0; i < m.t.size(); ++i) if (m.s[i] != surface) { m.t[n] = m.t[i]; m.s[n++] = m.s[i]; }
    m.t.resize(n);
    m.s.resize(n);
}

// ─── Simplification: edge collapse with quadric error ──────────────────────

class Quadric {
public:
    void add(V3 n, float d, double w) {
        const double v[4] = {n.x, n.y, n.z, d};
        int k = 0;
        for (int i = 0; i < 4; ++i) for (int j = i; j < 4; ++j) q_[k++] += w * v[i] * v[j];
    }
    void add(const Quadric& o) { for (int k = 0; k < 10; ++k) q_[k] += o.q_[k]; }
    double error(V3 p) const {
        const double x = p.x, y = p.y, z = p.z;
        return q_[0] * x * x + 2 * q_[1] * x * y + 2 * q_[2] * x * z + 2 * q_[3] * x + q_[4] * y * y + 2 * q_[5] * y * z
             + 2 * q_[6] * y + q_[7] * z * z + 2 * q_[8] * z + q_[9];
    }
    bool best(V3& p) const {
        const double a = q_[0], b = q_[1], c = q_[2], d = q_[4], e = q_[5], f = q_[7];
        const double r0 = -q_[3], r1 = -q_[6], r2 = -q_[8];
        const double c0 = d * f - e * e, c1 = c * e - b * f, c2 = b * e - c * d, det = a * c0 + b * c1 + c * c2;
        const double scale = a + d + f;
        if (std::fabs(det) < 1e-4 * scale * scale * scale) return false;
        p.x = static_cast<float>((r0 * c0 + r1 * c1 + r2 * c2) / det);
        p.y = static_cast<float>((r0 * c1 + r1 * (a * f - c * c) + r2 * (b * c - a * e)) / det);
        p.z = static_cast<float>((r0 * c2 + r1 * (b * c - a * e) + r2 * (a * d - b * b)) / det);
        return true;
    }
private:
    double q_[10] = {};
};

/// Reduces to about `target` triangles; new vertices lie on the surface again. Borders
/// between surfaces keep their shape, vertices on z = 0 stay there, no edge grows beyond `longest`.
inline void simplify(Solid& m, const Field& shape, size_t target, float longest) {
    const size_t n = m.p.size();
    std::vector<Quadric> q(n);
    std::vector<std::vector<uint32_t>> of(n);          // triangles around each vertex
    std::map<std::pair<uint32_t, uint32_t>, std::array<int, 2>> edges;
    std::vector<char> alive(m.t.size(), 1), gone(n, 0);
    std::vector<uint32_t> version(n, 0);
    std::vector<V3> facing(n);
    for (size_t i = 0; i < n; ++i) facing[i] = normalize(gradient(shape, m.p[i]));
    const auto normalOf = [&](const Tri& t) { return cross(m.p[t[1]] - m.p[t[0]], m.p[t[2]] - m.p[t[0]]); };
    for (size_t i = 0; i < m.t.size(); ++i) {
        const V3 c = normalOf(m.t[i]);
        const float area = 0.5f * length(c);
        const V3 u = normalize(c);
        for (size_t k = 0; k < 3; ++k) {
            const uint32_t a = m.t[i][k], b = m.t[i][(k + 1) % 3];
            q[a].add(u, -dot(u, m.p[a]), area);
            of[a].push_back(static_cast<uint32_t>(i));
            auto [e, fresh] = edges.try_emplace(std::minmax(a, b), std::array<int, 2>{static_cast<int>(i), -1});
            if (!fresh) e->second[1] = static_cast<int>(i);
        }
    }
    for (const auto& [e, tri] : edges) {
        if (tri[1] >= 0 && m.s[static_cast<size_t>(tri[0])] == m.s[static_cast<size_t>(tri[1])]) continue;
        for (const int t : tri) {
            if (t < 0) continue;
            const V3 d = m.p[e.second] - m.p[e.first];
            const V3 side = normalize(cross(d, normalOf(m.t[static_cast<size_t>(t)])));
            const double w = 6.0 * dot(d, d);
            q[e.first].add(side, -dot(side, m.p[e.first]), w);
            q[e.second].add(side, -dot(side, m.p[e.first]), w);
        }
    }

    struct Step { double cost; uint32_t a, b, va, vb; V3 to; bool operator<(const Step& o) const { return cost > o.cost; } };
    std::priority_queue<Step> heap;
    const auto plan = [&](uint32_t a, uint32_t b) {
        Quadric sum = q[a];
        sum.add(q[b]);
        const bool seam = std::fabs(m.p[a].z) < 1e-6f || std::fabs(m.p[b].z) < 1e-6f;
        const bool both = std::fabs(m.p[a].z) < 1e-6f && std::fabs(m.p[b].z) < 1e-6f;
        const float len = length(m.p[a] - m.p[b]);
        std::vector<V3> options{m.p[a], m.p[b], toSurface(shape, mix(m.p[a], m.p[b], 0.5f), 0.05f, 2)};
        V3 best;
        if (sum.best(best) && length(best - options[2]) < 0.7f * len) options.push_back(toSurface(shape, best, 0.02f, 2));
        // Long triangles over a bend shade badly even where they are close enough to the surface.
        // The small second term spreads the triangles evenly over flat areas.
        const double spread = 3e-4 * len * len * (1.0f - dot(facing[a], facing[b])) + 1e-9 * len;
        Step s{1e30, a, b, version[a], version[b], {}};
        for (V3 p : options) {
            if (seam && !both && std::fabs(p.z) > 1e-6f) continue;
            if (std::fabs(shape(p)) > 0.004f) continue;
            if (both) p.z = 0;
            const double c = sum.error(p) + spread;
            if (c < s.cost) { s.cost = c; s.to = p; }
        }
        heap.push(s);
    };
    for (const auto& e : edges) plan(e.first.first, e.first.second);
    edges.clear();

    size_t count = m.t.size();
    while (count > target && !heap.empty()) {
        const Step s = heap.top();
        heap.pop();
        if (gone[s.a] || gone[s.b] || version[s.a] != s.va || version[s.b] != s.vb) continue;

        // Neighbours of both ends: more than two in common would fold the surface.
        std::vector<uint32_t> ring[2];
        int shared = 0;
        bool ok = true;
        for (int k = 0; k < 2 && ok; ++k) {
            const uint32_t self = k ? s.b : s.a, other = k ? s.a : s.b;
            for (const uint32_t t : of[self]) {
                if (!alive[t]) continue;
                const Tri& tri = m.t[t];
                const bool both = tri[0] == other || tri[1] == other || tri[2] == other;
                if (both) { shared += k == 0; }
                else {
                    Tri moved = tri;
                    const V3 before = normalOf(tri);
                    V3 c[3];
                    for (size_t j = 0; j < 3; ++j) c[j] = moved[j] == self ? s.to : m.p[moved[j]];
                    const V3 after = cross(c[1] - c[0], c[2] - c[0]);
                    if (dot(normalize(before), normalize(after)) < 0.5f || length(after) < 1e-9f) { ok = false; break; }
                }
                for (const uint32_t v : tri) if (v != self) {
                    if (v != other && length(m.p[v] - s.to) > longest) { ok = false; break; }
                    if (std::find(ring[k].begin(), ring[k].end(), v) == ring[k].end()) ring[k].push_back(v);
                }
            }
        }
        if (!ok) continue;
        int common = 0;
        for (const uint32_t v : ring[0]) common += std::find(ring[1].begin(), ring[1].end(), v) != ring[1].end();
        if (common != shared) continue;

        m.p[s.a] = s.to;
        facing[s.a] = normalize(gradient(shape, s.to));
        q[s.a].add(q[s.b]);
        gone[s.b] = 1;
        for (const uint32_t t : of[s.b]) {
            if (!alive[t]) continue;
            Tri& tri = m.t[t];
            if (tri[0] == s.a || tri[1] == s.a || tri[2] == s.a) { alive[t] = 0; --count; continue; }
            for (uint32_t& v : tri) if (v == s.b) v = s.a;
            of[s.a].push_back(t);
        }
        of[s.b].clear();
        ++version[s.a];
        std::vector<uint32_t> around;
        std::vector<uint32_t> kept;
        for (const uint32_t t : of[s.a]) {
            if (!alive[t]) continue;
            kept.push_back(t);
            for (const uint32_t v : m.t[t]) if (v != s.a && std::find(around.begin(), around.end(), v) == around.end()) around.push_back(v);
        }
        of[s.a] = std::move(kept);
        for (const uint32_t v : around) plan(s.a, v);
    }

    Solid out;
    std::vector<uint32_t> number(n, UINT32_MAX);
    for (size_t i = 0; i < m.t.size(); ++i) {
        if (!alive[i]) continue;
        Tri t = m.t[i];
        for (uint32_t& v : t) {
            if (number[v] == UINT32_MAX) { number[v] = static_cast<uint32_t>(out.p.size()); out.p.push_back(m.p[v]); }
            v = number[v];
        }
        out.t.push_back(t);
        out.s.push_back(m.s[i]);
    }
    m = std::move(out);
}

/// Adds the mirror image of a half model that ends at z = 0.
inline void mirror(Solid& m) {
    const size_t n = m.p.size(), t = m.t.size();
    std::vector<uint32_t> twin(n);
    for (size_t i = 0; i < n; ++i) {
        if (std::fabs(m.p[i].z) < 2e-4f) { m.p[i].z = 0; twin[i] = static_cast<uint32_t>(i); continue; }
        twin[i] = static_cast<uint32_t>(m.p.size());
        const V3 p = m.p[i];
        m.p.push_back({p.x, p.y, -p.z});
    }
    for (size_t i = 0; i < t; ++i) {
        const Tri q = m.t[i];
        m.t.push_back({twin[q[0]], twin[q[2]], twin[q[1]]});
        m.s.push_back(m.s[i]);
    }
}

// ─── Rays, for baked light ─────────────────────────────────────────────────

class RayTree {
public:
    explicit RayTree(std::vector<std::array<V3, 3>> triangles) : tri_(std::move(triangles)) {
        if (!tri_.empty()) split(0, tri_.size());
    }
    bool hit(V3 from, V3 dir, float reach) const {
        if (nodes_.empty()) return false;
        const V3 inv{1.0f / dir.x, 1.0f / dir.y, 1.0f / dir.z};
        int stack[64], top = 0;
        stack[top++] = 0;
        while (top) {
            const Node& n = nodes_[static_cast<size_t>(stack[--top])];
            const float ax = (n.lo.x - from.x) * inv.x, bx = (n.hi.x - from.x) * inv.x;
            const float ay = (n.lo.y - from.y) * inv.y, by = (n.hi.y - from.y) * inv.y;
            const float az = (n.lo.z - from.z) * inv.z, bz = (n.hi.z - from.z) * inv.z;
            const float t0 = std::max({std::min(ax, bx), std::min(ay, by), std::min(az, bz), 0.0f});
            const float t1 = std::min({std::max(ax, bx), std::max(ay, by), std::max(az, bz), reach});
            if (!(t0 <= t1)) continue;
            if (n.right) { stack[top++] = n.left; stack[top++] = n.right; continue; }
            for (size_t i = n.first; i < n.first + n.count; ++i) if (hits(tri_[i], from, dir, reach)) return true;
        }
        return false;
    }
private:
    struct Node { V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f}; int left = 0, right = 0; size_t first = 0, count = 0; };

    static bool hits(const std::array<V3, 3>& t, V3 o, V3 d, float reach) {
        const V3 e1 = t[1] - t[0], e2 = t[2] - t[0], p = cross(d, e2);
        const float det = dot(e1, p);
        if (std::fabs(det) < 1e-12f) return false;
        const V3 s = o - t[0];
        const float u = dot(s, p) / det;
        if (u < 0 || u > 1) return false;
        const V3 q = cross(s, e1);
        const float v = dot(d, q) / det;
        if (v < 0 || u + v > 1) return false;
        const float k = dot(e2, q) / det;
        return k > 1e-4f && k < reach;
    }
    int split(size_t first, size_t count) {
        const int self = static_cast<int>(nodes_.size());
        nodes_.emplace_back();
        Node n;
        for (size_t i = first; i < first + count; ++i) for (const V3 p : tri_[i]) {
            n.lo = {std::min(n.lo.x, p.x), std::min(n.lo.y, p.y), std::min(n.lo.z, p.z)};
            n.hi = {std::max(n.hi.x, p.x), std::max(n.hi.y, p.y), std::max(n.hi.z, p.z)};
        }
        n.first = first;
        n.count = count;
        if (count > 6) {
            const V3 d = n.hi - n.lo;
            const int axis = d.x > d.y && d.x > d.z ? 0 : d.y > d.z ? 1 : 2;
            const auto key = [axis](const std::array<V3, 3>& t) {
                return axis == 0 ? t[0].x + t[1].x + t[2].x : axis == 1 ? t[0].y + t[1].y + t[2].y : t[0].z + t[1].z + t[2].z;
            };
            const size_t half = count / 2;
            const auto from = tri_.begin() + static_cast<long>(first);
            std::nth_element(from, from + static_cast<long>(half), from + static_cast<long>(count),
                             [&](const auto& a, const auto& b) { return key(a) < key(b); });
            n.left = split(first, half);
            n.right = split(first + half, count - half);
        }
        nodes_[static_cast<size_t>(self)] = n;
        return self;
    }
    std::vector<std::array<V3, 3>> tri_;
    std::vector<Node> nodes_;
};

} // namespace miles::view::build

#endif // MILES_TOOLS_VIEW_SOLID_HPP
