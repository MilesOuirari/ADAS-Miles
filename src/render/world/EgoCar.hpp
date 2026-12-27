#ifndef ADAS_RENDER_WORLD_EGO_CAR_HPP
#define ADAS_RENDER_WORLD_EGO_CAR_HPP

/**
 * @file EgoCar.hpp
 * @brief The ego vehicle: a lofted fastback, so it is never mistaken for traffic.
 *
 * It fills more of the image than anything else and is mostly seen from behind,
 * which is where the car kit is plainest. The body is a skin over nine cross-
 * sections; glass and lamps are insets of that skin, so all lines stay flush.
 */

#include "Vehicles.hpp"
#include "data/DataModels.hpp"

namespace adas::render::world {

class EgoCarBuilder {
public:
    static void build(Model& out) {
        EgoCarBuilder b;
        b.skin();
        b.glass();
        b.ends(out);
        b.details();
        for (const float32 side : { -1.0f, 1.0f }) {
            for (const float32 x : { kFrontAxle, kRearAxle }) {
                b.arch(x, side);
                out.wheels.push_back({ { x, kHubHeight, side * 0.785f }, kHubHeight, 0.25f, x > 0.0f });
            }
        }
        out.size = { kEgoLength, kEgoHeight, kEgoWidth };
        b.m_.weld();
        out.mesh.upload(b.m_);
    }

private:
    static constexpr float32 kFrontAxle = 1.42f, kRearAxle = -1.38f;
    static constexpr float32 kHubHeight = 0.355f, kArchRadius = 0.405f;
    static constexpr int     kRing = 9;         ///< Points from the sill to the roof centre
    static constexpr int     kSubdivide = 4;    ///< Patches are twisted: skin and inset must follow the same surface

    struct Section { float32 x; std::array<glm::vec2, kRing> p; };   ///< p = (half width, height)

    static const std::vector<Section>& sections() {
        // x       sill            lower door       crease          waist           shoulder        belt line       roof rail       roof curve      centre
        static const std::vector<Section> s = {
            { -2.28f, { { { 0.70f, 0.36f }, { 0.80f, 0.46f }, { 0.85f, 0.62f }, { 0.85f, 0.76f }, { 0.81f, 0.93f }, { 0.74f, 1.00f }, { 0.58f, 1.025f }, { 0.30f, 1.035f }, { 0.0f, 1.04f } } } },
            { -2.08f, { { { 0.78f, 0.27f }, { 0.87f, 0.40f }, { 0.905f, 0.60f }, { 0.90f, 0.78f }, { 0.865f, 0.95f }, { 0.77f, 1.05f }, { 0.62f, 1.090f }, { 0.32f, 1.110f }, { 0.0f, 1.115f } } } },
            { -1.45f, { { { 0.82f, 0.23f }, { 0.90f, 0.38f }, { 0.925f, 0.60f }, { 0.92f, 0.79f }, { 0.885f, 0.95f }, { 0.80f, 1.04f }, { 0.61f, 1.290f }, { 0.33f, 1.335f }, { 0.0f, 1.350f } } } },
            { -0.80f, { { { 0.82f, 0.22f }, { 0.89f, 0.38f }, { 0.915f, 0.60f }, { 0.91f, 0.79f }, { 0.875f, 0.93f }, { 0.81f, 1.01f }, { 0.60f, 1.410f }, { 0.33f, 1.455f }, { 0.0f, 1.470f } } } },
            {  0.00f, { { { 0.82f, 0.22f }, { 0.88f, 0.38f }, { 0.910f, 0.60f }, { 0.905f, 0.78f }, { 0.870f, 0.91f }, { 0.81f, 0.98f }, { 0.60f, 1.435f }, { 0.33f, 1.485f }, { 0.0f, 1.500f } } } },
            {  0.55f, { { { 0.82f, 0.22f }, { 0.89f, 0.38f }, { 0.915f, 0.60f }, { 0.905f, 0.77f }, { 0.870f, 0.89f }, { 0.80f, 0.96f }, { 0.60f, 1.365f }, { 0.33f, 1.420f }, { 0.0f, 1.435f } } } },
            {  1.30f, { { { 0.82f, 0.23f }, { 0.90f, 0.38f }, { 0.925f, 0.60f }, { 0.915f, 0.76f }, { 0.870f, 0.86f }, { 0.79f, 0.92f }, { 0.68f, 0.950f }, { 0.36f, 0.985f }, { 0.0f, 0.995f } } } },
            {  1.95f, { { { 0.78f, 0.24f }, { 0.87f, 0.38f }, { 0.900f, 0.56f }, { 0.885f, 0.69f }, { 0.830f, 0.78f }, { 0.74f, 0.83f }, { 0.60f, 0.850f }, { 0.32f, 0.880f }, { 0.0f, 0.890f } } } },
            {  2.29f, { { { 0.62f, 0.30f }, { 0.72f, 0.40f }, { 0.760f, 0.53f }, { 0.750f, 0.62f }, { 0.700f, 0.68f }, { 0.62f, 0.71f }, { 0.50f, 0.725f }, { 0.28f, 0.740f }, { 0.0f, 0.745f } } } },
        };
        return s;
    }

    static glm::vec3 point(size_t i, int j, float32 side) {
        const Section& s = sections()[i];
        const glm::vec2 q = s.p[static_cast<size_t>(j)];
        return { s.x, q.y, side * q.x };
    }

    /// Bilinear position on the patch between sections i, i+1 and ring points j, j+1.
    static glm::vec3 patch(size_t i, int j, float32 side, float32 u, float32 v) {
        return glm::mix(glm::mix(point(i, j, side), point(i + 1, j, side), u),
                        glm::mix(point(i, j + 1, side), point(i + 1, j + 1, side), u), v);
    }
    static glm::vec3 patchNormal(size_t i, int j, float32 side) {
        const glm::vec3 n = glm::cross(point(i + 1, j + 1, side) - point(i, j, side), point(i, j + 1, side) - point(i + 1, j, side));
        return glm::normalize(n) * side;
    }

    /// Vertex normal: average over the neighbouring patches, but never across a crease.
    static glm::vec3 smoothNormal(size_t i, int j, float32 side, size_t patch_i, int patch_j) {
        const glm::vec3 own = patchNormal(patch_i, patch_j, side);
        glm::vec3 sum(0.0f);
        for (int di = -1; di <= 0; ++di) {
            for (int dj = -1; dj <= 0; ++dj) {
                const int a = static_cast<int>(i) + di, b = j + dj;
                if (a < 0 || a + 1 >= static_cast<int>(sections().size()) || b < 0) continue;
                // The centre line mirrors itself.
                const glm::vec3 n = b < kRing - 1 ? patchNormal(static_cast<size_t>(a), b, side)
                                                  : patchNormal(static_cast<size_t>(a), kRing - 2, -side);
                if (glm::dot(n, own) > 0.80f) sum += n;
            }
        }
        return glm::normalize(sum);
    }

    void skin() {
        m_.ao(0.40f, 1.0f, 0.18f, 0.70f);
        for (size_t i = 0; i + 1 < sections().size(); ++i) {
            for (int j = 0; j + 1 < kRing; ++j) {
                if (j == 0) m_.matte(rgb(0x33363C), 0.3f);   // dark sill cladding makes the body look lighter on its feet
                else        m_.color(rgb(0xFFFFFF)).material(Material::PAINT);
                // Fine tiles around the wheels: the arch is cut out tile by tile, the lip hides the steps.
                const float32 x0 = sections()[i].x, x1 = sections()[i + 1].x;
                const boolean cut = j < 4 && (touchesArch(x0, x1, kFrontAxle) || touchesArch(x0, x1, kRearAxle));
                const int nu = cut ? static_cast<int>(std::ceil((x1 - x0) / 0.035f)) : kSubdivide, nv = cut ? 6 : kSubdivide;
                for (const float32 side : { -1.0f, 1.0f }) {
                    for (int a = 0; a < nu; ++a) {
                        for (int b = 0; b < nv; ++b) {
                            const float32 u0 = static_cast<float32>(a) / static_cast<float32>(nu), u1 = static_cast<float32>(a + 1) / static_cast<float32>(nu);
                            const float32 v0 = static_cast<float32>(b) / static_cast<float32>(nv), v1 = static_cast<float32>(b + 1) / static_cast<float32>(nv);
                            const glm::vec3 c = patch(i, j, side, 0.5f * (u0 + u1), 0.5f * (v0 + v1));
                            if (cut && (inArch(c, kFrontAxle) || inArch(c, kRearAxle))) continue;
                            tile(i, j, side, u0, u1, v0, v1, 0.0f);
                        }
                    }
                }
            }
        }
        // Floor pan, only there to cast a closed shadow.
        m_.matte(rgb(0x1C1D20)).box({ -2.1f, 0.22f, -0.78f }, { 2.0f, 0.26f, 0.78f }, true);
    }

    static boolean touchesArch(float32 x0, float32 x1, float32 axle) { return x1 > axle - kArchRadius && x0 < axle + kArchRadius; }
    static boolean inArch(const glm::vec3& p, float32 axle) {
        return glm::length(glm::vec2(p.x - axle, p.y - kHubHeight)) < kArchRadius + 0.012f;
    }

    /// The part [u0, u1] x [v0, v1] of a patch, optionally raised off the skin.
    void tile(size_t i, int j, float32 side, float32 u0, float32 u1, float32 v0, float32 v1, float32 lift) {
        const glm::vec3 n00 = smoothNormal(i, j, side, i, j),     n10 = smoothNormal(i + 1, j, side, i, j);
        const glm::vec3 n01 = smoothNormal(i, j + 1, side, i, j), n11 = smoothNormal(i + 1, j + 1, side, i, j);
        const auto put = [&](float32 u, float32 v) {
            // Raised along the shared vertex normal, so neighbouring insets meet without a gap.
            const glm::vec3 n = glm::normalize(glm::mix(glm::mix(n00, n10, u), glm::mix(n01, n11, u), v));
            return m_.vertex(patch(i, j, side, u, v) + lift * n, n);
        };
        const uint32 k = put(u0, v0);
        put(u1, v0);
        put(u1, v1);
        put(u0, v1);
        m_.indices.insert(m_.indices.end(), { k, k + 1, k + 2, k, k + 2, k + 3 });
    }
    void inset(size_t i, int j, float32 side, float32 u0, float32 u1, float32 v0, float32 v1) {
        for (int a = 0; a < kSubdivide; ++a) {
            for (int b = 0; b < kSubdivide; ++b) {
                const auto at = [](float32 lo, float32 hi, int k) { return lo + (hi - lo) * static_cast<float32>(k) / static_cast<float32>(kSubdivide); };
                tile(i, j, side, at(u0, u1, a), at(u0, u1, a + 1), at(v0, v1, b), at(v0, v1, b + 1), 0.009f);
            }
        }
    }

    void glass() {
        m_.noAo().color(rgb(0x1D242B)).material(Material::GLASS);
        for (const float32 side : { -1.0f, 1.0f }) {
            // Side windows between belt line and roof rail, tapering into the C-pillar.
            inset(2, 5, side, 0.30f, 1.0f, 0.12f, 0.80f);
            inset(3, 5, side, 0.0f, 0.93f, 0.12f, 0.88f);
            inset(4, 5, side, 0.0f, 1.0f, 0.12f, 0.88f);
            inset(5, 5, side, 0.0f, 0.62f, 0.14f, 0.84f);
            for (int j = 6; j < kRing - 1; ++j) {
                const float32 v0 = j == 6 ? 0.10f : 0.0f;
                inset(1, j, side, 0.16f, 1.0f, v0, 1.0f);    // rear window
                inset(2, j, side, 0.0f, 0.80f, v0, 1.0f);
                inset(2, j, side, 0.86f, 1.0f, v0, 1.0f);    // glass roof
                inset(3, j, side, 0.0f, 1.0f, v0, 1.0f);
                inset(4, j, side, 0.0f, 0.82f, v0, 1.0f);
                inset(5, j, side, 0.04f, 0.95f, v0, 1.0f);   // windscreen
            }
        }
    }

    /// Flat front and rear faces that close the skin.
    void ends(Model& out) {
        m_.ao(0.45f, 1.0f, 0.25f, 0.70f).color(rgb(0xFFFFFF)).material(Material::PAINT);
        for (const size_t i : { size_t{ 0 }, sections().size() - 1 }) {
            const float32 f = i == 0 ? -1.0f : 1.0f;
            const uint32 centre = m_.vertex({ sections()[i].x, 0.7f * sections()[i].p[4].y, 0.0f }, { f, 0.0f, 0.0f });
            std::array<uint32, 2> sill{};
            for (const float32 side : { -1.0f, 1.0f }) {
                const uint32 first = static_cast<uint32>(m_.vertices.size());
                sill[side > 0.0f ? 1 : 0] = first;
                for (int j = 0; j < kRing; ++j) m_.vertex(point(i, j, side), { f, 0.12f, 0.0f });
                for (uint32 j = 0; j + 1 < static_cast<uint32>(kRing); ++j) m_.indices.insert(m_.indices.end(), { centre, first + j, first + j + 1 });
            }
            m_.indices.insert(m_.indices.end(), { centre, sill[0], sill[1] });
        }

        // ─── Rear: light bar over the full width, recessed plate, dark diffuser ───
        constexpr float32 x = -2.285f;
        m_.noAo().matte(rgb(0x17191C), 0.6f);
        m_.box({ x - 0.012f, 0.825f, -0.800f }, { x + 0.02f, 0.935f, 0.800f }, true);
        const auto lamp = [&](LampSlot slot, const Rgb& c, const glm::vec3& lo, const glm::vec3& hi, float32 radius, boolean glows) {
            m_.color(c).lamp(slot).box(lo, hi, true);
            if (glows) out.lamps.push_back({ { lo.x < 0.0f ? lo.x : hi.x, 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z) }, slot, radius });
        };
        lamp(LampSlot::TAIL, rgb(0xA8221C), { x - 0.020f, 0.868f, -0.52f }, { x - 0.010f, 0.892f, 0.52f }, 0.1f, false);
        for (const float32 side : { -1.0f, 1.0f }) {
            const auto span = [side](float32 a, float32 b) { return glm::vec2(std::min(side * a, side * b), std::max(side * a, side * b)); };
            const LampSlot turn = side < 0.0f ? LampSlot::INDICATOR_LEFT : LampSlot::INDICATOR_RIGHT;
            const glm::vec2 tail = span(0.52f, 0.785f), amber = span(0.60f, 0.785f);
            lamp(LampSlot::TAIL, rgb(0xB8241E), { x - 0.022f, 0.868f, tail.x }, { x - 0.008f, 0.925f, tail.y }, 0.14f, true);
            lamp(turn, rgb(0x7A3A1C), { x - 0.022f, 0.835f, amber.x }, { x - 0.008f, 0.860f, amber.y }, 0.12f, true);
            const glm::vec2 head = span(0.38f, 0.70f), day = span(0.44f, 0.68f);
            m_.matte(rgb(0x17191C), 0.6f).box({ 2.24f, 0.545f, head.x }, { 2.305f, 0.645f, head.y }, true);
            lamp(LampSlot::HEAD, rgb(0xF2F4F6), { 2.30f, 0.585f, day.x }, { 2.315f, 0.630f, day.y }, 0.15f, true);
            lamp(turn, rgb(0xC98A3A), { 2.30f, 0.555f, day.x }, { 2.312f, 0.572f, day.y }, 0.11f, true);
            // Reflectors low in the bumper.
            const glm::vec2 cat = span(0.60f, 0.76f);
            m_.matte(rgb(0x8E1F1B), 0.6f).box({ x - 0.012f, 0.475f, cat.x }, { x, 0.505f, cat.y }, true);
        }
        m_.matte(rgb(0xF0F0EC), 0.2f).box({ x - 0.012f, 0.655f, -0.26f }, { x, 0.765f, 0.26f }, true);
        m_.matte(rgb(0x1F4FA8), 0.2f).box({ x - 0.014f, 0.655f, -0.26f }, { x, 0.765f, -0.225f }, true);
        m_.ao(0.6f, 1.0f, 0.25f, 0.45f).matte(rgb(0x2A2C31), 0.3f);
        m_.bevelBox({ x - 0.03f, 0.27f, -0.73f }, { x + 0.30f, 0.455f, 0.73f }, 0.045f);
        m_.noAo().matte(rgb(0x17191C), 0.4f).box({ 2.27f, 0.32f, -0.52f }, { 2.31f, 0.48f, 0.52f }, true);
    }

    void details() {
        // Tail edge that carries the third brake light.
        m_.noAo().color(rgb(0xFFFFFF)).material(Material::PAINT);
        m_.bevelBox({ -2.33f, 1.055f, -0.64f }, { -2.06f, 1.105f, 0.64f }, 0.022f);
        m_.color(rgb(0x6E1A16)).lamp(LampSlot::TAIL).box({ -2.336f, 1.070f, -0.20f }, { -2.325f, 1.088f, 0.20f }, true);
        for (const float32 side : { -1.0f, 1.0f }) {
            m_.color(rgb(0xFFFFFF)).material(Material::PAINT);
            const float32 a = side * 0.86f, b = side * 1.07f;
            m_.bevelBox({ 0.66f, 0.96f, std::min(a, b) }, { 0.90f, 1.09f, std::max(a, b) }, 0.035f);
            m_.matte(rgb(0x17191C), 0.3f).box({ 0.70f, 0.93f, side * 0.90f - 0.05f }, { 0.84f, 0.97f, side * 0.90f + 0.05f });
            // Flush door handles and the shut line of the rear door.
            m_.matte(rgb(0x2A2C31), 0.3f);
            for (const float32 x : { -0.62f, 0.22f }) m_.box({ x, 0.835f, side * 0.898f - 0.006f }, { x + 0.20f, 0.855f, side * 0.898f + 0.006f }, true);
        }
        m_.matte(rgb(0x17191C), 0.4f).extrude({ { -1.40f, 1.350f }, { -1.16f, 1.395f }, { -1.36f, 1.435f }, { -1.41f, 1.435f } }, 0.020f, 0.006f);
    }

    /// Wheel housing behind the cut-out and a slim cladding lip around it.
    void arch(float32 x, float32 side) {
        constexpr int n = 20;
        // Half width of the body at a height, so the lip hugs the door curvature.
        const auto flank = [](float32 y) { return y < 0.38f ? 0.83f + (y - 0.23f) * 0.47f : y < 0.60f ? 0.90f + (y - 0.38f) * 0.114f : 0.925f; };
        const auto at = [&](int k, float32 radius, float32 lift) {
            const float32 a = kPi * (-0.11f + 1.22f * static_cast<float32>(k) / static_cast<float32>(n));
            const float32 y = kHubHeight + radius * std::sin(a);
            return glm::vec3(x + radius * std::cos(a), y, side * (flank(y) + lift));
        };
        const auto face = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) {
            if (side > 0.0f) m_.quad(b, a, d, c); else m_.quad(a, b, c, d);
        };
        const glm::vec3 in(0.0f, 0.0f, -side * 0.34f);
        for (int k = 0; k < n; ++k) {
            const glm::vec3 a = at(k, kArchRadius, 0.012f), b = at(k + 1, kArchRadius, 0.012f);
            m_.noAo().matte(rgb(0x121316));
            m_.quad(a, b, b + in, a + in);
            face(at(k, 0.0f, -0.30f), at(k + 1, 0.0f, -0.30f), b + in, a + in);
            m_.ao(0.5f, 1.0f, 0.2f, 0.6f).matte(rgb(0x33363C), 0.3f);
            face(a, b, at(k + 1, kArchRadius + 0.055f, 0.010f), at(k, kArchRadius + 0.055f, 0.010f));
            m_.quad(at(k, kArchRadius + 0.055f, 0.010f), at(k + 1, kArchRadius + 0.055f, 0.010f), at(k + 1, kArchRadius + 0.055f, -0.02f), at(k, kArchRadius + 0.055f, -0.02f));
        }
    }

    MeshBuilder m_;
};

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_EGO_CAR_HPP
