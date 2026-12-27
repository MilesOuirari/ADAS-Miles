#ifndef ADAS_RENDER_WORLD_VEHICLES_HPP
#define ADAS_RENDER_WORLD_VEHICLES_HPP

/**
 * @file Vehicles.hpp
 * @brief Car kit import and the procedural truck, bus, motorcycle, signals and signs.
 */

#include "Mesh.hpp"

namespace adas::render::world {

struct WheelMount {
    glm::vec3 pos;              ///< Hub, local frame
    float32   radius = 0.34f;
    float32   width  = 0.24f;
    boolean   steers = false;
};

struct LampMount {
    glm::vec3 pos;
    LampSlot  slot = LampSlot::HEAD;
    float32   radius = 0.1f;
};

/// A mesh with everything that is attached to it at run time.
struct Model {
    GpuMesh                 mesh;
    glm::vec3               size{ 4.5f, 1.5f, 1.85f };   ///< Length, height, width as built
    std::vector<WheelMount> wheels;
    std::vector<LampMount>  lamps;
    glm::vec3               paint{ 1.0f };               ///< Linear colour the model was designed with
    boolean                 repaint = true;              ///< False for liveries (taxi, police)
};

inline glm::vec3 toLinear(const Rgb& c) {
    const auto f = [](uint8 v) { return std::pow(static_cast<float32>(v) / 255.0f, 2.2f); };
    return { f(c[0]), f(c[1]), f(c[2]) };
}

// ─── Cars ──────────────────────────────────────────────────────────────────

/// Plain saloon used when the kit cannot be read.
inline void buildFallbackCar(Model& out) {
    MeshBuilder m;
    m.ao(0.45f, 1.0f, 0.15f, 0.8f).color(rgb(0xF2F2F2)).material(Material::PAINT);
    m.bevelBox({ -2.25f, 0.22f, -0.90f }, { 2.25f, 0.88f, 0.90f }, 0.14f);
    m.extrude({ { -1.75f, 0.86f }, { 1.05f, 0.86f }, { 0.35f, 1.46f }, { -1.20f, 1.46f } }, 0.80f, 0.10f);
    m.noAo().color(rgb(0x30363C)).material(Material::GLASS);
    m.extrude({ { -1.85f, 0.92f }, { 1.13f, 0.92f }, { 0.44f, 1.38f }, { -1.30f, 1.38f } }, 0.74f, 0.05f);
    m.box({ -1.15f, 0.95f, -0.815f }, { 0.35f, 1.34f, 0.815f });
    for (const float32 z : { -0.65f, 0.65f }) {
        m.color(rgb(0xF4EFD8)).lamp(LampSlot::HEAD).box({ 2.22f, 0.58f, z - 0.17f }, { 2.265f, 0.72f, z + 0.17f });
        m.color(rgb(0xB8322A)).lamp(LampSlot::TAIL).box({ -2.265f, 0.60f, z - 0.17f }, { -2.22f, 0.74f, z + 0.17f });
        out.lamps.push_back({ { 2.27f, 0.65f, z }, LampSlot::HEAD, 0.12f });
        out.lamps.push_back({ { -2.27f, 0.67f, z }, LampSlot::TAIL, 0.12f });
        const LampSlot ind = z < 0.0f ? LampSlot::INDICATOR_LEFT : LampSlot::INDICATOR_RIGHT;
        for (const float32 x : { -2.24f, 2.24f }) {
            m.color(rgb(0xC8742A)).lamp(ind).box({ x - 0.03f, 0.6f, z * 1.31f - 0.03f }, { x + 0.03f, 0.72f, z * 1.31f + 0.03f });
            out.lamps.push_back({ { x * 1.02f, 0.66f, z * 1.31f }, ind, 0.1f });
        }
    }
    for (const float32 x : { -1.35f, 1.35f }) {
        for (const float32 z : { -0.78f, 0.78f }) out.wheels.push_back({ { x, 0.34f, z }, 0.34f, 0.24f, x > 0.0f });
    }
    out.mesh.upload(m);
}

// ─── Wheel: unit radius, unit width, axle along z ──────────────────────────

inline MeshBuilder buildWheel() {
    MeshBuilder m;
    constexpr int n = 18;
    constexpr glm::vec2 tyre[] = { { 0.68f, 0.44f }, { 0.76f, 0.50f }, { 0.93f, 0.50f }, { 1.00f, 0.34f },
                                   { 1.00f, -0.34f }, { 0.93f, -0.50f }, { 0.76f, -0.50f }, { 0.68f, -0.44f } };
    const auto at = [](const glm::vec2& p, int k) {
        const float32 a = 2.0f * kPi * static_cast<float32>(k) / static_cast<float32>(n);
        return glm::vec3(p.x * std::cos(a), p.x * std::sin(a), p.y);
    };
    m.matte(rgb(0x2E2E33), 0.15f);
    for (size_t i = 0; i + 1 < std::size(tyre); ++i) {
        for (int k = 0; k < n; ++k) m.quad(at(tyre[i], k), at(tyre[i], k + 1), at(tyre[i + 1], k + 1), at(tyre[i + 1], k));
    }
    for (const float32 f : { -1.0f, 1.0f }) {
        m.matte(rgb(0x3C3E44));
        m.cylinder({ 0, 0, f * 0.10f }, { 0, 0, f * 0.24f }, 0.70f, 0.70f, n);
        m.matte(rgb(0xA9ADB8), 0.5f);
        for (int k = 0; k < n; ++k) {
            const glm::vec3 a = at({ 0.70f, f * 0.45f }, k), b = at({ 0.70f, f * 0.45f }, k + 1);
            const glm::vec3 c = at({ 0.60f, f * 0.34f }, k + 1), d = at({ 0.60f, f * 0.34f }, k);
            if (f > 0.0f) m.quad(d, a, b, c); else m.quad(c, b, a, d);
        }
        for (int k = 0; k < 5; ++k) {
            m.transform(glm::mat4(glm::vec4(std::cos(1.2566f * static_cast<float32>(k)), std::sin(1.2566f * static_cast<float32>(k)), 0, 0),
                                  glm::vec4(-std::sin(1.2566f * static_cast<float32>(k)), std::cos(1.2566f * static_cast<float32>(k)), 0, 0),
                                  glm::vec4(0, 0, 1, 0), glm::vec4(0, 0, 0, 1)));
            m.box({ 0.08f, -0.085f, f * 0.33f - 0.05f }, { 0.64f, 0.085f, f * 0.33f + 0.05f }, true);
        }
        m.transform(glm::mat4(1.0f));
        m.cylinder({ 0, 0, f * 0.24f }, { 0, 0, f * 0.42f }, 0.17f, 0.14f, 10);
    }
    return m;
}

// ─── Articulated truck, 12 x 3.6 x 2.5 m ───────────────────────────────────

inline void buildTruck(Model& out) {
    MeshBuilder m;
    const Rgb frame = rgb(0x33363B), trim = rgb(0x4A4E55), metal = rgb(0xAEB4BA);

    // Trailer: box body with a coloured curtain side.
    m.ao(0.70f, 1.0f, 1.0f, 2.2f).matte(rgb(0xE9EAEA), 0.25f);
    m.bevelBox({ -6.0f, 1.12f, -1.25f }, { 3.05f, 3.60f, 1.25f }, 0.05f);
    m.color(rgb(0xF4F4F4)).material(Material::CLOTH, 0, 0, 0.15f);
    m.bevelBox({ -5.72f, 1.34f, -1.262f }, { 2.80f, 3.40f, 1.262f }, 0.01f);
    m.noAo().matte(rgb(0xD8DADC), 0.2f);
    for (float32 x = -5.0f; x < 2.6f; x += 1.25f) m.box({ x - 0.025f, 1.34f, -1.272f }, { x + 0.025f, 3.40f, 1.272f });

    // Rear doors, the view following traffic has most of the time.
    m.ao(0.80f, 1.0f, 1.1f, 2.2f).matte(rgb(0xF1F1F0), 0.25f);
    m.box({ -6.03f, 1.20f, -1.17f }, { -6.0f, 3.50f, -0.015f }, true);
    m.box({ -6.03f, 1.20f, 0.015f }, { -6.0f, 3.50f, 1.17f }, true);
    m.noAo().matte(metal, 0.5f);
    for (const float32 z : { -0.88f, -0.30f, 0.30f, 0.88f }) {
        m.cylinder({ -6.06f, 1.24f, z }, { -6.06f, 3.46f, z }, 0.022f, 0.022f, 6, false);
        m.box({ -6.085f, 1.72f, z - 0.03f }, { -6.05f, 1.80f, z + 0.20f }, true);
    }
    for (const float32 y : { 1.45f, 2.3f, 3.2f }) {
        m.box({ -6.05f, y, -1.21f }, { -5.99f, y + 0.08f, -1.05f }, true);
        m.box({ -6.05f, y, 1.05f }, { -5.99f, y + 0.08f, 1.21f }, true);
    }
    // Reflective contour tape.
    m.matte(rgb(0xD23B30), 0.4f);
    for (const float32 z : { -1.20f, 1.13f }) m.box({ -6.045f, 1.24f, z }, { -6.0f, 3.48f, z + 0.07f }, true);
    m.box({ -6.045f, 3.43f, -1.2f }, { -6.0f, 3.50f, 1.2f }, true);

    // Chassis, light bar, underrun guard, mud flaps.
    m.ao(0.45f, 0.9f, 0.4f, 1.2f).matte(frame);
    m.box({ -5.95f, 0.86f, -0.45f }, { 5.0f, 1.12f, 0.45f }, true);
    m.box({ -6.0f, 0.84f, -1.22f }, { -5.82f, 1.12f, 1.22f }, true);
    m.box({ -5.98f, 0.42f, -1.15f }, { -5.88f, 0.56f, 1.15f }, true);
    for (const float32 z : { -0.55f, 0.55f }) m.box({ -5.96f, 0.5f, z - 0.05f }, { -5.88f, 0.9f, z + 0.05f });
    m.matte(rgb(0x26282B));
    for (const float32 z : { -1.0f, 1.0f }) m.box({ -5.62f, 0.22f, z - 0.24f }, { -5.59f, 0.86f, z + 0.24f });
    m.noAo().matte(rgb(0xF4F4EE)).box({ -6.02f, 0.88f, -0.26f }, { -6.0f, 1.0f, 0.26f }, true);
    // Side skirts between the axles, fuel tank.
    m.ao(0.55f, 0.95f, 0.3f, 1.1f).matte(trim, 0.2f);
    for (const float32 z : { -1.21f, 1.21f }) m.box({ -2.35f, 0.42f, z - 0.02f }, { 0.95f, 1.0f, z + 0.02f }, true);
    m.matte(metal, 0.6f).cylinder({ 2.95f, 0.70f, 0.92f }, { 3.85f, 0.70f, 0.92f }, 0.27f, 0.27f, 12);
    m.cylinder({ 2.95f, 0.70f, -0.92f }, { 3.85f, 0.70f, -0.92f }, 0.27f, 0.27f, 12);

    // Cab over the front axle with a roof spoiler.
    m.ao(0.55f, 1.0f, 0.4f, 1.6f).color(rgb(0xF4F4F4)).material(Material::PAINT);
    m.extrude({ { 3.62f, 0.62f }, { 5.96f, 0.62f }, { 6.0f, 1.62f }, { 5.72f, 2.86f }, { 5.45f, 3.05f }, { 3.62f, 3.05f } }, 1.22f, 0.10f);
    m.extrude({ { 3.70f, 3.02f }, { 5.25f, 3.02f }, { 4.15f, 3.56f }, { 3.70f, 3.56f } }, 1.10f, 0.10f);
    m.matte(rgb(0x23262A));
    m.box({ 3.20f, 1.12f, -1.0f }, { 3.62f, 2.6f, 1.0f });
    m.box({ 5.95f, 0.70f, -0.82f }, { 6.0f, 1.45f, 0.82f }, true);
    m.noAo().matte(metal, 0.6f);
    for (const float32 y : { 0.86f, 1.05f, 1.24f }) m.box({ 5.98f, y, -0.78f }, { 6.01f, y + 0.05f, 0.78f }, true);
    m.ao(0.6f, 1.0f, 0.3f, 0.8f).matte(trim, 0.2f).bevelBox({ 5.55f, 0.34f, -1.24f }, { 6.0f, 0.72f, 1.24f }, 0.07f);
    m.noAo().color(rgb(0x2A3138)).material(Material::GLASS);
    const auto screen = [&](float32 u, float32 z) {   // along the raked windscreen
        return glm::vec3(6.0f + (5.72f - 6.0f) * u + 0.012f, 1.62f + (2.86f - 1.62f) * u, z);
    };
    m.quad(screen(0.06f, 1.08f), screen(0.06f, -1.08f), screen(0.86f, -1.04f), screen(0.86f, 1.04f));
    for (const float32 f : { -1.0f, 1.0f }) {
        const glm::vec3 a(4.55f, 1.72f, f * 1.228f), b(5.72f, 1.62f, f * 1.228f), c(5.50f, 2.68f, f * 1.228f), d(4.55f, 2.68f, f * 1.228f);
        if (f > 0.0f) m.quad(a, b, c, d); else m.quad(b, a, d, c);
    }
    m.matte(rgb(0x23262A)).box({ 5.62f, 2.80f, -1.12f }, { 6.05f, 2.88f, 1.12f }, true);
    for (const float32 z : { -1.42f, 1.42f }) {
        m.box({ 5.52f, 1.85f, z - 0.05f }, { 5.70f, 2.45f, z + 0.10f }, true);
        m.box({ 5.56f, 2.38f, std::min(z, 1.1f * z / 1.42f) }, { 5.62f, 2.42f, std::max(z, 1.1f * z / 1.42f) }, true);
    }

    for (const float32 f : { -1.0f, 1.0f }) {
        const LampSlot ind = f < 0.0f ? LampSlot::INDICATOR_LEFT : LampSlot::INDICATOR_RIGHT;
        const auto lamp = [&](LampSlot slot, const Rgb& c, const glm::vec3& at, const glm::vec3& half, float32 radius) {
            m.color(c).lamp(slot).box(at - half, at + half, true);
            out.lamps.push_back({ at + glm::vec3(at.x > 0.0f ? half.x : -half.x, 0, 0), slot, radius });
        };
        lamp(LampSlot::HEAD, rgb(0xF2F0E2), { 6.0f, 0.54f, f * 0.92f }, { 0.02f, 0.08f, 0.19f }, 0.16f);
        lamp(ind, rgb(0xD9822B), { 5.98f, 0.54f, f * 1.18f }, { 0.03f, 0.08f, 0.05f }, 0.12f);
        lamp(LampSlot::TAIL, rgb(0xB8322A), { -6.02f, 0.97f, f * 0.86f }, { 0.02f, 0.075f, 0.17f }, 0.16f);
        lamp(ind, rgb(0xD9822B), { -6.02f, 0.97f, f * 1.12f }, { 0.02f, 0.075f, 0.075f }, 0.13f);
        for (const float32 x : { 4.75f, 1.55f, -3.15f, -4.35f }) {
            out.wheels.push_back({ { x, 0.50f, f * 1.0f }, 0.50f, x > 4.0f ? 0.32f : 0.46f, x > 4.0f });
        }
    }
    out.size = { 12.0f, 3.60f, 2.5f };
    out.mesh.upload(m);
}

// ─── City bus, 11.5 x 3.1 x 2.5 m ──────────────────────────────────────────

inline void buildBus(Model& out) {
    MeshBuilder m;
    constexpr float32 hl = 5.75f;
    m.ao(0.55f, 1.0f, 0.3f, 1.5f).color(rgb(0xF4F4F4)).material(Material::PAINT);
    m.bevelBox({ -hl, 0.32f, -1.24f }, { hl, 2.92f, 1.24f }, 0.13f);
    m.color(rgb(0xF4F4F4)).material(Material::CLOTH, 0, 0, 0.3f);
    m.box({ -hl + 0.16f, 0.36f, -1.248f }, { hl - 0.16f, 0.92f, 1.248f });
    m.noAo().matte(rgb(0xE4E6E7), 0.2f);
    m.bevelBox({ -4.6f, 2.88f, -0.95f }, { -1.6f, 3.10f, 0.95f }, 0.07f);
    m.bevelBox({ 0.6f, 2.88f, -0.85f }, { 2.9f, 3.05f, 0.85f }, 0.07f);

    // Continuous dark window band, divided by slim posts.
    const auto pane = [&](float32 x0, float32 x1, float32 y0, float32 y1, float32 f) {
        const float32 z = f * 1.256f;
        m.color(rgb(0x2B3137)).material(Material::GLASS, static_cast<uint8>(LampSlot::INTERIOR));
        if (f > 0.0f) m.quad({ x0, y0, z }, { x1, y0, z }, { x1, y1, z }, { x0, y1, z });
        else          m.quad({ x1, y0, z }, { x0, y0, z }, { x0, y1, z }, { x1, y1, z });
    };
    m.matte(rgb(0x24272B));
    m.box({ -5.35f, 1.28f, -1.250f }, { 5.45f, 2.48f, 1.250f });
    for (float32 x = -5.30f; x < 5.0f; x += 1.52f) {
        pane(x, x + 1.45f, 1.33f, 2.43f, -1.0f);
        const boolean door = std::abs(x + 0.72f - 0.0f) < 0.8f || x > 3.4f;
        if (!door) pane(x, x + 1.45f, 1.33f, 2.43f, 1.0f);
    }
    for (const float32 c : { 0.05f, 4.55f }) {   // doors on the kerb side
        m.matte(rgb(0x24272B)).box({ c - 0.72f, 0.40f, 1.0f }, { c + 0.72f, 2.50f, 1.252f });
        pane(c - 0.66f, c - 0.03f, 0.50f, 2.43f, 1.0f);
        pane(c + 0.03f, c + 0.66f, 0.50f, 2.43f, 1.0f);
    }

    // Front: windscreen and destination display.
    m.matte(rgb(0x24272B)).box({ hl - 0.05f, 1.05f, -1.10f }, { hl + 0.012f, 2.82f, 1.10f }, true);
    m.color(rgb(0x2B3137)).material(Material::GLASS, static_cast<uint8>(LampSlot::INTERIOR));
    m.quad({ hl + 0.02f, 1.12f, 1.04f }, { hl + 0.02f, 1.12f, -1.04f }, { hl + 0.02f, 2.42f, -1.04f }, { hl + 0.02f, 2.42f, 1.04f });
    // Rear: window, engine grille, line display.
    m.matte(rgb(0x24272B)).box({ -hl - 0.012f, 1.62f, -0.98f }, { -hl + 0.05f, 2.80f, 0.98f }, true);
    m.color(rgb(0x2B3137)).material(Material::GLASS, static_cast<uint8>(LampSlot::INTERIOR));
    m.quad({ -hl - 0.02f, 1.68f, -0.92f }, { -hl - 0.02f, 1.68f, 0.92f }, { -hl - 0.02f, 2.44f, 0.92f }, { -hl - 0.02f, 2.44f, -0.92f });
    m.matte(rgb(0x3A3E43));
    m.box({ -hl - 0.015f, 0.72f, -0.75f }, { -hl + 0.05f, 1.42f, 0.75f }, true);
    m.matte(rgb(0x585E65), 0.3f);
    for (float32 y = 0.80f; y < 1.36f; y += 0.12f) m.box({ -hl - 0.03f, y, -0.70f }, { -hl, y + 0.045f, 0.70f }, true);
    m.matte(rgb(0xF4F4EE)).box({ -hl - 0.03f, 0.50f, -0.26f }, { -hl, 0.62f, 0.26f }, true);
    m.ao(0.6f, 1.0f, 0.25f, 0.6f).matte(rgb(0x4A4E55), 0.2f);
    m.bevelBox({ -hl - 0.05f, 0.28f, -1.22f }, { -hl + 0.35f, 0.48f, 1.22f }, 0.05f);
    m.bevelBox({ hl - 0.35f, 0.28f, -1.22f }, { hl + 0.05f, 0.62f, 1.22f }, 0.05f);
    m.noAo();
    // Destination display: a row of lit bars, abstract because no route is known.
    m.color(rgb(0x6A4A1E)).lamp(LampSlot::INTERIOR);
    for (const float32 f : { -1.0f, 1.0f }) {
        const float32 x = f * (hl + 0.022f);
        for (int k = 0; k < 9; ++k) {
            const float32 z = -0.62f + 0.155f * static_cast<float32>(k), h = (k * 5 % 3) ? 0.16f : 0.09f;
            m.box({ x - 0.006f, 2.60f - 0.5f * h + 0.02f, z - 0.045f }, { x + 0.006f, 2.60f + 0.5f * h + 0.02f, z + 0.045f }, true);
        }
    }
    m.matte(rgb(0x24272B));
    for (const float32 z : { -1.42f, 1.42f }) {
        m.box({ hl - 0.02f, 2.05f, z - 0.06f }, { hl + 0.12f, 2.55f, z + 0.10f }, true);
        m.box({ hl - 0.02f, 2.52f, std::min(z, z * 0.8f) }, { hl + 0.04f, 2.57f, std::max(z, z * 0.8f) }, true);
    }

    for (const float32 f : { -1.0f, 1.0f }) {
        const LampSlot ind = f < 0.0f ? LampSlot::INDICATOR_LEFT : LampSlot::INDICATOR_RIGHT;
        const auto lamp = [&](LampSlot slot, const Rgb& c, const glm::vec3& at, const glm::vec3& half, float32 radius) {
            m.color(c).lamp(slot).box(at - half, at + half, true);
            out.lamps.push_back({ at + glm::vec3(at.x > 0.0f ? half.x : -half.x, 0, 0), slot, radius });
        };
        lamp(LampSlot::HEAD, rgb(0xF2F0E2), { hl + 0.0f, 0.82f, f * 0.90f }, { 0.03f, 0.09f, 0.20f }, 0.16f);
        lamp(ind, rgb(0xD9822B), { hl - 0.02f, 0.82f, f * 1.12f }, { 0.03f, 0.09f, 0.05f }, 0.12f);
        lamp(LampSlot::TAIL, rgb(0xB8322A), { -hl - 0.0f, 1.05f, f * 1.03f }, { 0.03f, 0.17f, 0.09f }, 0.17f);
        lamp(ind, rgb(0xD9822B), { -hl - 0.0f, 1.36f, f * 1.03f }, { 0.03f, 0.10f, 0.09f }, 0.14f);
        for (const float32 x : { 3.05f, -2.95f }) {
            // Dark arch so the wheel does not sit on a flat wall.
            m.matte(rgb(0x1C1E21));
            const glm::vec3 c(x, 0.48f, f * 1.05f);
            m.cylinder(c, c + glm::vec3(0, 0, f * 0.212f), 0.60f, 0.60f, 16);
            out.wheels.push_back({ { x, 0.48f, f * 1.13f }, 0.48f, 0.30f, x > 0.0f });
        }
    }
    out.size = { 11.5f, 3.10f, 2.5f };
    out.mesh.upload(m);
}

// ─── Motorcycle with rider, 2.2 x 1.6 x 0.8 m ──────────────────────────────

inline void buildMotorcycle(Model& out) {
    MeshBuilder m;
    const Rgb dark = rgb(0x2B2D31), steel = rgb(0x9AA0A6), denim = rgb(0x39465C), boots = rgb(0x26231F);
    const auto limb = [&](const glm::vec3& a, const glm::vec3& b, float32 ra, float32 rb) {
        m.cylinder(a, b, ra, rb, 8, true);
        m.blob(b, glm::vec3(rb * 1.03f), 4, 7, 0.0f, 1, false);
    };
    m.ao(0.55f, 1.0f, 0.2f, 0.9f);
    m.matte(dark, 0.3f).bevelBox({ -0.30f, 0.32f, -0.15f }, { 0.34f, 0.74f, 0.15f }, 0.06f);          // engine
    m.matte(steel, 0.6f).cylinder({ 0.05f, 0.36f, 0.20f }, { -0.72f, 0.44f, 0.24f }, 0.045f, 0.065f, 8);   // exhaust
    m.matte(dark, 0.3f);
    for (const float32 z : { -0.09f, 0.09f }) {
        m.cylinder({ -0.10f, 0.45f, z }, { -0.70f, 0.32f, z }, 0.035f, 0.03f, 6);                       // swing arm
        m.matte(steel, 0.6f).cylinder({ 0.72f, 0.32f, z }, { 0.45f, 0.98f, z }, 0.028f, 0.032f, 6);
        m.matte(dark, 0.3f);
    }
    m.color(rgb(0xF4F4F4)).material(Material::PAINT);
    m.extrude({ { -0.05f, 0.74f }, { 0.44f, 0.72f }, { 0.50f, 0.92f }, { 0.30f, 1.04f }, { 0.02f, 0.94f } }, 0.15f, 0.05f);  // tank
    m.extrude({ { -0.95f, 0.90f }, { -0.45f, 0.74f }, { -0.20f, 0.80f }, { -0.45f, 0.90f }, { -0.95f, 0.98f } }, 0.12f, 0.04f);   // tail
    m.extrude({ { 0.42f, 0.70f }, { 0.68f, 0.76f }, { 0.78f, 0.94f }, { 0.58f, 1.14f }, { 0.42f, 1.06f } }, 0.20f, 0.07f);   // fairing
    m.extrude({ { 0.50f, 0.62f }, { 0.94f, 0.58f }, { 0.86f, 0.67f }, { 0.60f, 0.70f } }, 0.075f, 0.02f);                      // front mudguard
    m.matte(rgb(0x1F2023)).bevelBox({ -0.62f, 0.86f, -0.13f }, { 0.02f, 0.95f, 0.13f }, 0.04f);          // seat
    m.noAo().color(rgb(0x59656E)).material(Material::GLASS);
    m.quad({ 0.66f, 1.08f, 0.14f }, { 0.66f, 1.08f, -0.14f }, { 0.46f, 1.30f, -0.10f }, { 0.46f, 1.30f, 0.10f });
    m.matte(dark, 0.3f).cylinder({ 0.42f, 1.03f, -0.37f }, { 0.42f, 1.03f, 0.37f }, 0.02f, 0.02f, 6);
    for (const float32 z : { -0.38f, 0.38f }) m.bevelBox({ 0.44f, 1.16f, z - 0.07f }, { 0.48f, 1.25f, z + 0.07f }, 0.015f);
    m.matte(rgb(0xF2F2EC)).box({ -0.99f, 0.62f, -0.09f }, { -0.97f, 0.76f, 0.09f }, true);
    m.matte(dark).box({ -0.97f, 0.60f, -0.10f }, { -0.80f, 0.88f, 0.10f }, true);

    // Rider: leaning slightly forward, hands on the bar, feet on the pegs.
    m.matte(denim);
    for (const float32 z : { -1.0f, 1.0f }) {
        limb({ -0.26f, 0.98f, 0.11f * z }, { 0.16f, 0.90f, 0.23f * z }, 0.095f, 0.070f);
        limb({ 0.16f, 0.90f, 0.23f * z }, { -0.12f, 0.50f, 0.22f * z }, 0.070f, 0.050f);
    }
    m.matte(boots);
    for (const float32 z : { -0.22f, 0.22f }) m.bevelBox({ -0.18f, 0.38f, z - 0.05f }, { 0.12f, 0.50f, z + 0.05f }, 0.03f);
    m.ao(0.75f, 1.0f, 0.95f, 1.2f).color(rgb(0xF4F4F4)).material(Material::CLOTH);
    m.blob({ -0.27f, 1.00f, 0.0f }, { 0.16f, 0.13f, 0.18f }, 5, 9, 0.0f, 1, false);
    m.transform(glm::mat4(glm::vec4(0.92f, -0.38f, 0, 0), glm::vec4(0.38f, 0.92f, 0, 0), glm::vec4(0, 0, 1, 0), glm::vec4(-0.27f, 0.98f, 0, 1)));
    m.bevelBox({ -0.125f, 0.0f, -0.20f }, { 0.125f, 0.47f, 0.20f }, 0.08f);
    m.transform(glm::mat4(1.0f));
    for (const float32 z : { -1.0f, 1.0f }) {
        m.blob({ -0.08f, 1.38f, 0.21f * z }, { 0.085f, 0.085f, 0.085f }, 5, 8, 0.0f, 1, false);
        limb({ -0.08f, 1.38f, 0.21f * z }, { 0.16f, 1.16f, 0.33f * z }, 0.068f, 0.052f);
        limb({ 0.16f, 1.16f, 0.33f * z }, { 0.40f, 1.05f, 0.33f * z }, 0.052f, 0.040f);
    }
    m.noAo().color(rgb(0xF4F4F4)).material(Material::PAINT).blob({ 0.02f, 1.60f, 0.0f }, { 0.155f, 0.150f, 0.135f }, 7, 12, 0.0f, 1, false);
    m.color(rgb(0x23282E)).material(Material::GLASS).blob({ 0.06f, 1.595f, 0.0f }, { 0.125f, 0.065f, 0.122f }, 6, 12, 0.0f, 1, false);

    const auto lamp = [&](LampSlot slot, const Rgb& c, const glm::vec3& lo, const glm::vec3& hi, float32 radius) {
        m.color(c).lamp(slot).box(lo, hi, true);
        out.lamps.push_back({ { lo.x > 0.0f ? hi.x : lo.x, 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z) }, slot, radius });
    };
    lamp(LampSlot::HEAD, rgb(0xF2F0E2), { 0.72f, 0.88f, -0.09f }, { 0.79f, 0.98f, 0.09f }, 0.14f);
    lamp(LampSlot::TAIL, rgb(0xB8322A), { -1.00f, 0.88f, -0.10f }, { -0.95f, 0.96f, 0.10f }, 0.14f);
    lamp(LampSlot::INDICATOR_LEFT,  rgb(0xD9822B), { -0.95f, 0.80f, -0.24f }, { -0.89f, 0.86f, -0.16f }, 0.10f);
    lamp(LampSlot::INDICATOR_RIGHT, rgb(0xD9822B), { -0.95f, 0.80f, 0.16f }, { -0.89f, 0.86f, 0.24f }, 0.10f);
    out.wheels = { { { 0.74f, 0.32f, 0.0f }, 0.32f, 0.13f, true }, { { -0.72f, 0.32f, 0.0f }, 0.32f, 0.17f, false } };
    out.size = { 2.2f, 1.75f, 0.8f };
    out.mesh.upload(m);
}

// ─── Body parts of a pedestrian ────────────────────────────────────────────

/// Rounded limb hanging from the origin: length 1 along -y, radius 1 at the top, `taper` at the end.
inline MeshBuilder buildLimb(float32 taper) {
    MeshBuilder m;
    m.color(rgb(0xFFFFFF)).material(Material::CLOTH);
    m.cylinder({ 0, -1, 0 }, { 0, 0, 0 }, taper, 1.0f, 9, true);
    return m;
}

inline MeshBuilder buildBall() {
    MeshBuilder m;
    m.color(rgb(0xFFFFFF)).material(Material::CLOTH).blob({ 0, 0, 0 }, glm::vec3(1.0f), 7, 11, 0.0f, 1, false);
    return m;
}

/// Unit torso: hips at y = 0, shoulders at y = 1, half depth and half width 1.
inline MeshBuilder buildTorso() {
    MeshBuilder m;
    m.color(rgb(0xFFFFFF)).material(Material::CLOTH);
    constexpr int n = 12;
    struct Ring { float32 y, x, z; };
    constexpr Ring rings[] = { { 0.0f, 0.86f, 0.80f }, { 0.25f, 0.86f, 0.76f }, { 0.70f, 1.0f, 0.96f }, { 0.90f, 0.92f, 1.0f }, { 1.0f, 0.55f, 0.62f }, { 1.06f, 0.34f, 0.26f } };
    const auto dir = [](int k) {
        const float32 a = 2.0f * kPi * static_cast<float32>(k) / static_cast<float32>(n);
        return glm::vec2(std::cos(a), std::sin(a));
    };
    for (size_t r = 0; r + 1 < std::size(rings); ++r) {
        for (int k = 0; k < n; ++k) {
            const glm::vec2 a = dir(k + 1), b = dir(k);
            const auto put = [&](const Ring& q, const glm::vec2& u) {
                const float32 slope = r >= 3 ? 0.8f : 0.0f;
                return m.vertex({ q.x * u.x, q.y, q.z * u.y }, { u.x, slope, u.y });
            };
            const uint32 i = put(rings[r], a);
            put(rings[r], b);
            put(rings[r + 1], b);
            put(rings[r + 1], a);
            m.indices.insert(m.indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 });
        }
    }
    return m;
}

// ─── Street furniture that shows live state ────────────────────────────────

/// One side of a signalised junction: pole at the origin, mast arm over two lanes to the left.
inline void buildSignalRig(Model& out, float32 mirror) {
    MeshBuilder m;
    const Rgb steel = rgb(0x596168), housing = rgb(0x23262A);
    m.ao(0.7f, 1.0f, 0.0f, 1.0f).matte(steel, 0.35f);
    m.cylinder({ 0, 0, 0 }, { 0, 1.0f, 0 }, 0.15f, 0.13f, 10, false);
    m.cylinder({ 0, 1.0f, 0 }, { 0, 6.2f, 0 }, 0.10f, 0.075f, 10, true);
    m.noAo().cylinder({ 0, 5.95f, 0 }, { 0, 6.15f, -mirror * 6.9f }, 0.07f, 0.045f, 8, true);
    m.cylinder({ 0, 5.0f, 0 }, { 0, 6.0f, -mirror * 1.5f }, 0.035f, 0.035f, 6, false);
    const auto head = [&](float32 z, float32 y0, float32 scale) {
        const float32 r = 0.135f * scale, pitch = 0.36f * scale, w = 0.21f * scale, x = -0.20f;
        m.matte(rgb(0xE8E8E4)).box({ x + 0.02f, y0 - 0.08f * scale, z - w - 0.09f }, { x + 0.04f, y0 + 3.0f * pitch + 0.08f * scale, z + w + 0.09f }, true);
        m.matte(housing).box({ x + 0.005f, y0 - 0.05f * scale, z - w - 0.055f }, { x + 0.045f, y0 + 3.0f * pitch + 0.05f * scale, z + w + 0.055f }, true);
        m.matte(housing, 0.2f).bevelBox({ x - 0.10f, y0, z - w }, { x + 0.14f, y0 + 3.0f * pitch, z + w }, 0.035f);
        constexpr LampSlot slots[] = { LampSlot::SIGNAL_GREEN, LampSlot::SIGNAL_YELLOW, LampSlot::SIGNAL_RED };
        constexpr Rgb      off[]   = { rgb(0x17402B), rgb(0x4A3913), rgb(0x471A17) };
        for (int k = 0; k < 3; ++k) {
            const glm::vec3 c(x - 0.10f, y0 + (static_cast<float32>(k) + 0.5f) * pitch, z);
            m.color(off[k]).lamp(slots[k]).cylinder(c, c - glm::vec3(0.02f, 0, 0), r, r, 16);
            out.lamps.push_back({ c - glm::vec3(0.05f, 0, 0), slots[k], r * 1.6f });
            // Visor: half a tube above the lens.
            m.matte(housing);
            for (int j = 0; j < 8; ++j) {
                const float32 a0 = kPi * (-0.08f + 1.16f * static_cast<float32>(j) / 8.0f), a1 = kPi * (-0.08f + 1.16f * static_cast<float32>(j + 1) / 8.0f);
                const glm::vec3 p0 = c + glm::vec3(0, std::sin(a0), std::cos(a0)) * (r * 1.12f), p1 = c + glm::vec3(0, std::sin(a1), std::cos(a1)) * (r * 1.12f);
                const glm::vec3 lip(-0.17f * scale, 0, 0);
                m.quad(p0, p1, p1 + lip, p0 + lip);
            }
        }
    };
    head(-mirror * 2.9f, 5.42f, 1.15f);
    head(-mirror * 6.4f, 5.50f, 1.15f);
    head(-mirror * 0.0f, 2.55f, 0.90f);
    out.size = glm::vec3(1.0f);
    out.mesh.upload(m);
}

/// Round sign on a post; the face looks back at the approaching driver.
inline void buildSpeedSign(Model& out) {
    MeshBuilder m;
    m.ao(0.7f, 1.0f, 0.0f, 0.8f).matte(rgb(0x8F979D), 0.35f);
    m.cylinder({ 0, 0, 0 }, { 0, 3.0f, 0 }, 0.045f, 0.045f, 8, true);
    constexpr int n = 28;
    constexpr float32 r = 0.48f, y = 2.62f, x = -0.075f;
    m.noAo().matte(rgb(0x9AA1A6), 0.2f).cylinder({ x, y, 0 }, { x + 0.02f, y, 0 }, r, r, n);
    m.color(rgb(0xFFFFFF)).material(Material::SIGN);
    const uint32 centre = m.vertex({ x - 0.005f, y, 0 }, { -1, 0, 0 }, { 0.5f, 0.5f });
    for (int k = 0; k < n; ++k) {
        const float32 a = 2.0f * kPi * static_cast<float32>(k) / static_cast<float32>(n);
        m.vertex({ x - 0.005f, y + r * std::sin(a), r * std::cos(a) }, { -1, 0, 0 }, { 0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a) });
    }
    for (int k = 0; k < n; ++k) {
        m.indices.insert(m.indices.end(), { centre, centre + 1 + static_cast<uint32>(k), centre + 1 + static_cast<uint32>((k + 1) % n) });
    }
    out.size = glm::vec3(1.0f);
    out.mesh.upload(m);
}

/// Blue square sign that marks a zebra crossing.
inline void buildCrossingSign(Model& out) {
    MeshBuilder m;
    m.ao(0.7f, 1.0f, 0.0f, 0.8f).matte(rgb(0x8F979D), 0.35f);
    m.cylinder({ 0, 0, 0 }, { 0, 2.95f, 0 }, 0.045f, 0.045f, 8, true);
    constexpr float32 x = -0.07f, y = 2.55f, h = 0.40f;
    const auto face = [&](std::initializer_list<glm::vec2> p, float32 lift) {   // (z, y)
        const uint32 first = static_cast<uint32>(m.vertices.size());
        for (const auto& q : p) m.vertex({ x - lift, y + q.y, q.x }, { -1, 0, 0 });
        for (uint32 k = 1; k + 1 < p.size(); ++k) m.indices.insert(m.indices.end(), { first, first + k, first + k + 1 });
    };
    m.noAo().matte(rgb(0xF4F4F0), 0.2f).box({ x, y - h - 0.025f, -h - 0.025f }, { x + 0.02f, y + h + 0.025f, h + 0.025f }, true);
    m.matte(rgb(0x1F5FB8), 0.2f);
    face({ { -h, -h }, { h, -h }, { h, h }, { -h, h } }, 0.004f);
    m.matte(rgb(0xF6F6F2), 0.2f);
    face({ { -0.32f, -0.27f }, { 0.32f, -0.27f }, { 0.0f, 0.31f } }, 0.008f);
    // Walking figure.
    m.matte(rgb(0x17181A));
    face({ { -0.035f, 0.075f }, { 0.0f, 0.050f }, { 0.035f, 0.075f }, { 0.035f, 0.125f }, { 0.0f, 0.150f }, { -0.035f, 0.125f } }, 0.012f);
    face({ { -0.045f, -0.08f }, { 0.040f, -0.08f }, { 0.035f, 0.045f }, { -0.030f, 0.045f } }, 0.012f);
    face({ { -0.045f, -0.07f }, { -0.115f, -0.215f }, { -0.075f, -0.225f }, { 0.0f, -0.08f } }, 0.012f);
    face({ { 0.0f, -0.08f }, { 0.070f, -0.225f }, { 0.110f, -0.215f }, { 0.045f, -0.07f } }, 0.012f);
    face({ { -0.030f, 0.040f }, { -0.115f, -0.045f }, { -0.090f, -0.065f }, { -0.020f, 0.0f } }, 0.012f);
    face({ { 0.020f, 0.0f }, { 0.095f, -0.055f }, { 0.110f, -0.030f }, { 0.030f, 0.040f } }, 0.012f);
    out.size = glm::vec3(1.0f);
    out.mesh.upload(m);
}

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_VEHICLES_HPP
