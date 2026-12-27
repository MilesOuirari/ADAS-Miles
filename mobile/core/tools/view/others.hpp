#ifndef MILES_TOOLS_VIEW_OTHERS_HPP
#define MILES_TOOLS_VIEW_OTHERS_HPP

/**
 * @file others.hpp
 * @brief Truck, bus, two-wheelers and person. Neutral figures without liveries
 *        or faces: the display knows the kind of a road user, not who it is.
 */

#include "cars.hpp"

namespace miles::view::build {

/// Packs both details and the shadow. `parts` adds everything that is not a car.
inline Model finishModel(const char* name, Model model, const std::function<void(Assembly&, bool fine)>& parts) {
    for (int lod = 0; lod < 2; ++lod) {
        Assembly a;
        parts(a, lod == 0);
        const RayTree rays = a.rays();
        model.lods[lod] = a.pack(rays);
        if (lod == 0) model.shadow = Assembly::groundShadow(rays, model.size);
        std::printf("%s, detail %d: %zu triangles, %zu vertices\n", name, lod, a.triangles(), model.lods[lod].vertices.size());
    }
    return model;
}

inline Bone wheelBone(float x, float radius, float z, bool steered) {
    Bone b;
    b.pivot  = {x, radius, z};
    b.radius = radius;
    b.joint  = steered ? Joint::STEERED_WHEEL : Joint::WHEEL;
    b.side   = static_cast<int8_t>(z < 0 ? -1 : z > 0 ? 1 : 0);
    return b;
}

/// Closed, simple truck wheel: seen small or in the shade.
inline void addTruckWheel(Assembly& a, const Bone& b, uint8_t bone, float width, int segments) {
    const int tyre = a.surface({Material::MATTE, 0x17181B, bone}), rim = a.surface({Material::METAL, 0x7F858C, bone});
    M4 place = translation(b.pivot);
    if (b.side < 0) place = place * rotationHeading(kPi);
    const float r = b.radius, w = 0.5f * width;
    a.lathe({{0.55f * r, -w}, {0.95f * r, -w}, {r, -0.8f * w}, {r, 0.8f * w}, {0.95f * r, w}, {0.60f * r, w}}, {}, segments, tyre, place);
    a.lathe({{0.60f * r, w}, {0.56f * r, 0.80f * w}, {0.30f * r, 0.45f * w}, {0.24f * r, 0.95f * w}, {0, 0.95f * w}}, {}, segments, rim, place);
}

// ─── Truck with box body, 10 x 3.6 x 2.5 m ─────────────────────────────────

inline Model truck() {
    Model m;
    m.size = {10.0f, 3.60f, 2.50f};
    m.bones = {Bone{}};
    for (const float side : {-1.0f, 1.0f}) {
        m.bones.push_back(wheelBone(3.75f, 0.50f, 1.02f * side, true));
        m.bones.push_back(wheelBone(-2.30f, 0.50f, 0.97f * side, false));
        m.bones.push_back(wheelBone(-3.62f, 0.50f, 0.97f * side, false));
    }
    const Field cab = [](V3 p) {
        float d = box(p, {3.94f, 1.80f, 0}, {1.05f, 1.22f, 1.21f}, 0.16f);
        d = smax(d, dot(p - V3{4.98f, 1.55f, 0}, normalize({1.0f, 0.235f, 0})), 0.10f);      // raked windscreen
        d = smin(d, smax(box(p, {3.75f, 3.10f, 0}, {0.80f, 0.42f, 1.08f}, 0.16f), dot(p - V3{4.62f, 3.02f, 0}, normalize({0.62f, 1.0f, 0})), 0.12f), 0.10f);
        return smax(d, 0.62f - std::hypot(p.x - 3.75f, p.y - 0.50f), 0.03f);
    };
    return finishModel("truck", m, [&](Assembly& a, bool fine) {
        const int paint = a.surface({Material::PAINT, 0xFFFFFF}), load = a.surface({Material::PAINT, 0xF2F4F7});
        const int glass = a.surface({Material::GLASS, 0x11161C}), trim = a.surface({Material::MATTE, 0x1D2024});
        const int seam  = a.surface({Material::MATTE, 0x3A3F46}), metal = a.surface({Material::METAL, 0x9AA1A9});
        const int tail  = a.surface({Material::TAIL, 0xB01A16}), head = a.surface({Material::HEAD, 0xE4EAF2});
        const int plate = a.surface({Material::MATTE, 0xDCDFE1}), dark = a.surface({Material::MATTE, 0x060607});
        const int steps = fine ? 3 : 1;

        a.pillow({-5.0f, 1.02f, -1.25f}, {2.62f, 3.60f, 1.25f}, 0.06f, steps, load);
        // Rear doors with their gap, locking bars and dark frame.
        const float x = -5.0f;
        for (const float side : {-1.0f, 1.0f}) {
            const float z0 = side < 0 ? -1.17f : 0.012f, z1 = side < 0 ? -0.012f : 1.17f;
            a.block({x - 0.022f, 1.13f, z0}, {x, 3.49f, z1}, load);
            if (fine) for (const float z : {0.30f, 0.86f}) a.tube({x - 0.045f, 1.18f, side * z}, {x - 0.045f, 3.44f, side * z}, 0.020f, 0.020f, 6, metal);
            if (fine) for (const float z : {0.30f, 0.86f}) a.block({x - 0.060f, 1.72f, side * z - 0.02f}, {x - 0.040f, 1.78f, side * z + 0.17f}, metal);
        }
        a.block({x - 0.008f, 1.10f, -1.20f}, {x + 0.02f, 3.52f, 1.20f}, seam);
        // Chassis, light bar and guard.
        a.block({-4.85f, 0.78f, -0.45f}, {4.6f, 1.03f, 0.45f}, trim);
        a.block({x + 0.02f, 0.80f, -1.20f}, {x + 0.24f, 1.03f, 1.20f}, trim);
        a.block({x + 0.05f, 0.42f, -1.12f}, {x + 0.14f, 0.55f, 1.12f}, trim);
        for (const float z : {-0.55f, 0.55f}) a.block({x + 0.06f, 0.5f, z - 0.05f}, {x + 0.14f, 0.85f, z + 0.05f}, trim);
        a.block({x - 0.004f, 0.845f, -0.26f}, {x + 0.03f, 0.955f, 0.26f}, plate);
        for (const float side : {-1.0f, 1.0f}) {
            const float a0 = side * 0.70f, a1 = side * 1.14f;
            a.block({x - 0.012f, 0.855f, std::min(a0, a1)}, {x + 0.03f, 0.965f, std::max(a0, a1)}, tail);
            a.block({x + 0.60f, 0.24f, side * 0.98f - 0.24f}, {x + 0.63f, 0.80f, side * 0.98f + 0.24f}, dark);
            const float s0 = side * 1.17f, s1 = side * 1.215f;
            a.block({-1.45f, 0.44f, std::min(s0, s1)}, {2.55f, 0.98f, std::max(s0, s1)}, trim);     // side guard
        }
        a.block({2.60f, 1.02f, -1.0f}, {2.95f, 2.70f, 1.0f}, trim);

        addSkin(a, cab, {2.7f, 0.45f, 0}, {5.15f, 3.75f, 1.35f}, fine ? 0.045f : 0.07f, fine ? 2600 : 600, 1.2f, paint);
        a.patch(cab, fine ? 12 : 6, fine ? 8 : 3, [&](float u, float v) { return Ray{{7.0f, mix(1.62f, 2.72f, v), mix(-1.04f, 1.04f, u)}, {-1, 0, 0}}; }, glass, 0.012f, false);
        a.patch(cab, 6, 4, [&](float u, float v) { return fromSide(mix(3.45f, 4.60f - 0.24f * v, u), mix(1.70f, 2.55f, v)); }, glass, 0.010f);
        a.patch(cab, fine ? 12 : 6, 4, [&](float u, float v) { return Ray{{7.0f, mix(0.66f, 1.42f, v), mix(-0.86f, 0.86f, u)}, {-1, 0, 0}}; }, trim, 0.010f, false);
        a.patch(cab, 4, 2, [&](float u, float v) { return Ray{{7.0f, mix(0.76f, 0.92f, v), mix(0.72f, 1.10f, u)}, {-1, 0, 0}}; }, head, 0.020f);
        for (const float side : {-1.0f, 1.0f}) {
            const float z = side * 1.40f;
            a.pillow({4.40f, 1.85f, z - 0.10f}, {4.56f, 2.50f, z + 0.10f}, 0.05f, 1, trim);
            a.tube({4.46f, 2.42f, side * 1.15f}, {4.48f, 2.42f, z}, 0.022f, 0.022f, 5, trim);
        }
        for (size_t b = 1; b < m.bones.size(); ++b)
            addTruckWheel(a, m.bones[b], static_cast<uint8_t>(b), m.bones[b].joint == Joint::STEERED_WHEEL ? 0.32f : 0.50f, fine ? 20 : 10);
    });
}

// ─── Bus, 11.5 x 3.1 x 2.5 m ───────────────────────────────────────────────

inline Model bus() {
    Model m;
    m.size = {11.5f, 3.24f, 2.50f};
    m.bones = {Bone{}};
    for (const float side : {-1.0f, 1.0f}) {
        m.bones.push_back(wheelBone(3.10f, 0.48f, 1.07f * side, true));
        m.bones.push_back(wheelBone(-3.05f, 0.48f, 1.07f * side, false));
    }
    const Field body = [](V3 p) { return box(p, {0, 1.70f, 0}, {5.75f, 1.40f, 1.25f}, 0.20f); };
    return finishModel("bus", m, [&](Assembly& a, bool fine) {
        const int paint = a.surface({Material::PAINT, 0xFFFFFF}), glass = a.surface({Material::GLASS, 0x11161C});
        const int trim  = a.surface({Material::MATTE, 0x1D2024}), post = a.surface({Material::MATTE, 0x07080A});
        const int tail  = a.surface({Material::TAIL, 0xB01A16}), head = a.surface({Material::HEAD, 0xE4EAF2});
        const int plate = a.surface({Material::MATTE, 0xDCDFE1}), dark = a.surface({Material::MATTE, 0x060607});
        const auto n = [fine](int near, int far) { return fine ? near : far; };

        a.pillow({-5.75f, 0.30f, -1.25f}, {5.75f, 3.10f, 1.25f}, 0.20f, n(5, 2), paint);
        const auto end = [](float side, float z, float y) { return Ray{{8.0f * side, y, z}, {-side, 0, 0}}; };
        // Window band, drawn round the corners at the rear.
        a.patch(body, 1, n(6, 3), [&](float u, float v) { return fromSide(mix(-5.52f, 5.54f, u), mix(1.32f, 2.62f, v)); }, glass, 0.006f);
        if (fine) for (float x = -4.0f; x < 5.0f; x += 1.5f) a.band(body, 2, [&, x](float t) { return fromSide(x, mix(1.32f, 2.62f, t)); }, 0.055f, post, 0.010f);
        a.patch(body, n(16, 6), n(5, 2), [&](float u, float v) { return end(-1, mix(-1.02f, 1.02f, u), mix(1.62f, 2.66f, v)); }, glass, 0.006f, false);
        a.patch(body, n(16, 6), n(6, 3), [&](float u, float v) { return end(1, mix(-1.10f, 1.10f, u), mix(1.12f, 2.72f, v)); }, glass, 0.006f, false);
        // Rear: engine cover, lamps, plate.
        a.patch(body, 6, 2, [&](float u, float v) { return end(-1, mix(-0.78f, 0.78f, u), mix(0.80f, 1.42f, v)); }, trim, 0.005f, false);
        if (fine) for (int k = 0; k < 5; ++k)
            a.patch(body, 2, 1, [&, k](float u, float v) { return end(-1, mix(-0.70f, 0.70f, u), 0.87f + 0.115f * static_cast<float>(k) + 0.045f * v); }, post, 0.009f, false);
        a.patch(body, 3, 3, [&](float u, float v) { return end(-1, mix(0.86f, 1.10f, u), mix(0.84f, 1.36f, v)); }, tail, 0.007f);
        a.patch(body, 1, 1, [&](float u, float v) { return end(-1, mix(-0.26f, 0.26f, u), mix(0.590f, 0.700f, v)); }, plate, 0.007f, false);
        a.patch(body, n(14, 6), n(4, 2), [&](float u, float v) { return end(-1, mix(-1.08f, 1.08f, u), mix(0.36f, 0.50f, v)); }, trim, 0.005f, false);
        a.patch(body, n(14, 6), n(4, 2), [&](float u, float v) { return end(1, mix(-1.08f, 1.08f, u), mix(0.36f, 0.62f, v)); }, trim, 0.005f, false);
        a.patch(body, 4, 1, [&](float u, float v) { return end(1, mix(0.72f, 1.12f, u), mix(0.74f, 0.88f, v)); }, head, 0.007f);
        // Roof units.
        a.pillow({-4.6f, 3.06f, -0.90f}, {-1.4f, 3.24f, 0.90f}, 0.07f, n(3, 1), paint);
        for (const float side : {-1.0f, 1.0f}) {
            a.pillow({5.62f, 1.95f, side * 1.42f - 0.09f}, {5.80f, 2.50f, side * 1.42f + 0.09f}, 0.05f, 1, trim);
            a.tube({5.62f, 2.52f, side * 1.10f}, {5.70f, 2.46f, side * 1.42f}, 0.025f, 0.025f, 5, trim);
            // Dark arches: the wheels sit just inside the flat side.
            for (const float x : {3.10f, -3.05f}) {
                const M4 place = translation({x, 0.48f, side * 1.2535f}) * (side < 0 ? rotationHeading(kPi) : M4{});
                const int count = n(24, 12);
                for (int k = 0; k < count; ++k) {
                    const auto rim = [&](int i) {
                        const float t = kPi * (-0.10f + 1.20f * static_cast<float>(i) / static_cast<float>(count));
                        return V3{0.60f * std::cos(t), 0.60f * std::sin(t), 0};
                    };
                    a.triangle(place, {0, 0, 0}, rim(k), rim(k + 1), {0, 0, 1}, dark);
                }
            }
        }
        for (size_t b = 1; b < m.bones.size(); ++b) {
            Bone w = m.bones[b];
            w.pivot.z += 0.06f * static_cast<float>(w.side);
            addTruckWheel(a, w, static_cast<uint8_t>(b), 0.28f, n(20, 10));
        }
    });
}

// ─── Two-wheelers and people ───────────────────────────────────────────────

/// Tyre and rim of a two-wheeler, turning around z.
inline void addThinWheel(Assembly& a, const Bone& b, uint8_t bone, float tyre_width, float tyre_height, int spokes, float spoke, int segments, bool disc) {
    const int tyre = a.surface({Material::MATTE, 0x17181B, bone}), rim = a.surface({Material::METAL, 0x9AA1A9, bone});
    const M4 place = translation(b.pivot);
    const float r = b.radius, w = 0.5f * tyre_width, in = r - tyre_height;
    a.lathe({{in, -0.7f * w}, {r - 0.4f * tyre_height, -w}, {r, -0.45f * w}, {r, 0.45f * w}, {r - 0.4f * tyre_height, w}, {in, 0.7f * w}}, {}, segments, tyre, place);
    a.lathe({{in, 0.7f * w}, {in - 0.022f, 0.5f * w}, {in - 0.022f, -0.5f * w}, {in, -0.7f * w}}, {}, segments, rim, place);
    if (disc) for (const float s : {-1.0f, 1.0f}) a.tube({0, 0, s * 0.055f}, {0, 0, s * 0.062f}, 0.15f, 0.15f, segments, rim, place);
    a.tube({0, 0, -0.7f * w - 0.02f}, {0, 0, 0.7f * w + 0.02f}, 0.030f, 0.030f, 8, rim, place);
    for (int k = 0; k < spokes; ++k) {
        const float t = 2 * kPi * static_cast<float>(k) / static_cast<float>(spokes);
        a.tube({0, 0, 0}, {(in - 0.01f) * std::cos(t), (in - 0.01f) * std::sin(t), 0}, 1.3f * spoke, spoke, spoke > 0.01f ? 5 : 3, rim, place, false);
    }
}

/// Round forms of a body: a skin of its own for each colour.
struct Form { Field shape; V3 lo, hi; int surface; size_t triangles; };

inline void addForms(Assembly& a, const std::vector<Form>& forms, bool fine) {
    for (const Form& f : forms) addSkin(a, f.shape, f.lo, f.hi, fine ? 0.014f : 0.026f, fine ? f.triangles : f.triangles / 4, fine ? 0.10f : 0.25f, f.surface);
}
/// One limb, on the side given by the sign of z; mirrored pairs belong to different bones.
inline void addLimb(Assembly& a, V3 from, V3 to, float ra, float rb, int surface, bool fine) {
    const Field f = [=](V3 p) { return limb(p, from, to, ra, rb); };
    const float r = std::max(ra, rb) + 0.03f;
    const V3 lo{std::min(from.x, to.x) - r, std::min(from.y, to.y) - r, std::min(from.z, to.z) - r};
    const V3 hi{std::max(from.x, to.x) + r, std::max(from.y, to.y) + r, std::max(from.z, to.z) + r};
    Solid m = extract(f, lo, hi, fine ? 0.018f : 0.035f);
    simplify(m, f, fine ? 200 : 60, 0.25f);
    for (int& s : m.s) s = surface;
    a.solid(m, f);
}

/// Trunk, neck and head of a rider, between hip and shoulders.
inline Field riderTrunk(V3 hip, V3 chest, V3 shoulder) {
    return [=](V3 p) {
        const V3 q{p.x, p.y, std::fabs(p.z)};
        float d = limb(q, hip, chest, 0.120f, 0.130f);
        d = smin(d, limb(q, {hip.x, hip.y, 0.045f}, {chest.x, chest.y, 0.065f}, 0.115f, 0.125f), 0.05f);
        return smin(d, limb(q, {chest.x, chest.y + 0.04f, 0.05f}, shoulder, 0.105f, 0.075f), 0.07f);
    };
}

inline Model motorcycle() {
    Model m;
    m.size = {2.20f, 1.65f, 0.82f};
    m.bones = {Bone{}, wheelBone(0.74f, 0.315f, 0, false), wheelBone(-0.70f, 0.315f, 0, false)};
    const V3 hip{-0.30f, 0.93f, 0}, chest{-0.09f, 1.26f, 0}, shoulder{-0.05f, 1.33f, 0.185f}, elbow{0.13f, 1.12f, 0.335f}, hand{0.40f, 1.045f, 0.315f};
    const V3 knee{0.17f, 0.83f, 0.235f}, ankle{-0.12f, 0.44f, 0.215f}, head{0.045f, 1.525f, 0};
    return finishModel("motorcycle", m, [&](Assembly& a, bool fine) {
        const int paint = a.surface({Material::PAINT, 0xFFFFFF}), dark = a.surface({Material::MATTE, 0x1B1D21});
        const int metal = a.surface({Material::METAL, 0x8E959D}), glass = a.surface({Material::GLASS, 0x151A20});
        const int jacket = a.surface({Material::SOFT, 0xDDE2E9}), trousers = a.surface({Material::SOFT, 0x767E8A}), boots = a.surface({Material::MATTE, 0x24272C});
        const int helmet = a.surface({Material::PAINT, 0xFFFFFF}), tail = a.surface({Material::TAIL, 0xB01A16}), lamp = a.surface({Material::HEAD, 0xE4EAF2});
        const int plate = a.surface({Material::MATTE, 0xDCDFE1});

        const Field tank = [](V3 p) { return ellipsoid(p, {0.20f, 0.88f, 0}, {0.29f, 0.135f, 0.165f}); };
        const Field cowl = [](V3 p) {
            const V3 q{p.x, p.y, std::fabs(p.z)};
            float d = ellipsoid(q, {0.56f, 0.93f, 0}, {0.27f, 0.185f, 0.175f});
            d = smin(d, ellipsoid(q, {0.34f, 0.64f, 0.10f}, {0.34f, 0.17f, 0.105f}), 0.09f);
            d = smin(d, limb(q, {-0.52f, 0.80f, 0.0f}, {-0.94f, 0.955f, 0.0f}, 0.100f, 0.055f), 0.06f);
            return smin(d, limb(q, {0.98f, 0.62f, 0}, {0.62f, 0.66f, 0}, 0.045f, 0.060f), 0.02f);
        };
        const Field engine = [](V3 p) {
            const V3 q{p.x, p.y, std::fabs(p.z)};
            float d = box(q, {0.05f, 0.50f, 0}, {0.30f, 0.20f, 0.145f}, 0.07f);
            d = smin(d, limb(q, {-0.10f, 0.45f, 0.10f}, {-0.68f, 0.325f, 0.10f}, 0.050f, 0.040f), 0.05f);
            return smin(d, limb(q, {-0.60f, 0.845f, 0}, {-0.02f, 0.80f, 0}, 0.085f, 0.095f), 0.06f);         // seat
        };
        const Field pipe = [](V3 p) { return limb({p.x, p.y, std::fabs(p.z)}, {-0.05f, 0.34f, 0.17f}, {-0.78f, 0.50f, 0.20f}, 0.040f, 0.060f); };
        const Field trunk = [&](V3 p) {
            const V3 q{p.x, p.y, std::fabs(p.z)};
            float d = riderTrunk(hip, chest, shoulder)(p);
            d = smin(d, limb(q, shoulder, elbow, 0.074f, 0.056f), 0.03f);
            return smin(d, limb(q, elbow, hand, 0.056f, 0.044f), 0.02f);
        };
        const Field legs = [&](V3 p) {
            const V3 q{p.x, p.y, std::fabs(p.z)};
            return smin(limb(q, {hip.x, hip.y - 0.02f, 0.085f}, knee, 0.105f, 0.072f), limb(q, knee, ankle, 0.070f, 0.052f), 0.03f);
        };
        const Field boot = [&](V3 p) { return limb({p.x, p.y, std::fabs(p.z)}, {ankle.x - 0.03f, 0.40f, ankle.z}, {ankle.x + 0.15f, 0.385f, ankle.z}, 0.055f, 0.045f); };
        const Field skull = [&](V3 p) { return smin(ellipsoid(p, head, {0.150f, 0.145f, 0.128f}), ellipsoid(p, head + V3{0.05f, -0.06f, 0}, {0.110f, 0.090f, 0.100f}), 0.05f); };
        addForms(a, {{tank, {-0.15f, 0.70f, 0}, {0.55f, 1.05f, 0.2f}, paint, 700},
                     {cowl, {-1.05f, 0.42f, 0}, {1.08f, 1.15f, 0.26f}, paint, 2200},
                     {engine, {-0.78f, 0.24f, 0}, {0.42f, 0.98f, 0.22f}, dark, 900},
                     {pipe, {-0.88f, 0.26f, 0}, {0.05f, 0.60f, 0.30f}, metal, 260},
                     {trunk, {-0.46f, 0.76f, 0}, {0.50f, 1.45f, 0.43f}, jacket, 2200},
                     {legs, {-0.44f, 0.36f, 0}, {0.28f, 1.06f, 0.35f}, trousers, 1200},
                     {boot, {-0.24f, 0.32f, 0}, {0.12f, 0.48f, 0.30f}, boots, 240},
                     {skull, {-0.15f, 1.34f, 0}, {0.24f, 1.70f, 0.16f}, helmet, 700}}, fine);
        a.patch(skull, fine ? 10 : 5, fine ? 5 : 3, [&](float u, float v) {
            const float t = mix(-1.15f, 1.15f, u);
            return Ray{{head.x + 0.5f * std::cos(t), head.y + mix(-0.055f, 0.062f, v), 0.5f * std::sin(t)}, {-std::cos(t), 0, -std::sin(t)}};
        }, glass, 0.004f, false);
        a.patch(cowl, 5, 4, [&](float u, float v) { return Ray{{1.6f, mix(0.86f, 0.98f, v), mix(-0.11f, 0.11f, u)}, {-1, 0, 0}}; }, lamp, 0.004f, false);
        a.pillow({-1.000f, 0.905f, -0.075f}, {-0.965f, 0.965f, 0.075f}, 0.012f, 1, tail);
        a.block({-1.045f, 0.600f, -0.085f}, {-1.030f, 0.745f, 0.085f}, plate);
        a.tube({-0.92f, 0.86f, 0}, {-1.030f, 0.66f, 0}, 0.025f, 0.018f, 5, dark);
        for (const float side : {-1.0f, 1.0f}) {
            a.tube({0.74f, 0.315f, side * 0.095f}, {0.47f, 0.99f, side * 0.095f}, 0.030f, 0.030f, fine ? 8 : 5, metal);
            a.tube({0.44f, 1.02f, side * 0.10f}, {0.39f, 1.045f, side * 0.38f}, 0.018f, 0.018f, 5, dark);
            a.pillow({0.46f, 1.19f, side * 0.33f - 0.065f}, {0.495f, 1.265f, side * 0.33f + 0.065f}, 0.014f, 1, dark);
            a.tube({0.47f, 1.06f, side * 0.20f}, {0.48f, 1.20f, side * 0.31f}, 0.009f, 0.009f, 4, dark);
        }
        for (uint8_t b = 1; b < 3; ++b) addThinWheel(a, m.bones[b], b, b == 1 ? 0.125f : 0.175f, 0.085f, 5, 0.020f, fine ? 24 : 12, true);
    });
}

inline Bone legBone(Joint joint, V3 pivot, float side, uint8_t parent, float radius = 0) {
    Bone b;
    b.joint = joint;
    b.pivot = pivot;
    b.side = static_cast<int8_t>(side);
    b.parent = parent;
    b.radius = radius;
    return b;
}

/// Bones: 1, 2 wheels, 3 crank, then thigh and shin of each side. Built with the right pedal in front.
inline Model bicycle() {
    Model m;
    m.size = {1.80f, 1.75f, 0.62f};
    constexpr float kCrank = 0.165f;
    const V3 crank{-0.09f, 0.30f, 0}, hip{-0.275f, 0.955f, 0.085f};
    const auto knee = [&](float side) { return side > 0 ? V3{0.135f, 0.785f, 0.105f} : V3{0.080f, 0.690f, -0.105f}; };
    const auto ankle = [&](float side) { return V3{crank.x + side * kCrank, crank.y, 0.115f * side} + kPedalToAnkle; };
    m.bones = {Bone{}, wheelBone(0.555f, 0.345f, 0, false), wheelBone(-0.545f, 0.345f, 0, false), legBone(Joint::CRANK, crank, 0, 0, kCrank)};
    for (const float side : {-1.0f, 1.0f}) {
        m.bones.push_back(legBone(Joint::THIGH, {hip.x, hip.y, hip.z * side}, side, 0));
        m.bones.push_back(legBone(Joint::SHIN, knee(side), side, static_cast<uint8_t>(m.bones.size() - 1)));
    }
    const V3 chest{-0.02f, 1.285f, 0}, shoulder{0.015f, 1.36f, 0.170f}, elbow{0.175f, 1.13f, 0.235f}, hand{0.385f, 1.035f, 0.230f}, head{0.105f, 1.560f, 0};
    return finishModel("bicycle", m, [&](Assembly& a, bool fine) {
        const int frame = a.surface({Material::PAINT, 0xFFFFFF}), dark = a.surface({Material::MATTE, 0x1B1D21});
        const int jacket = a.surface({Material::SOFT, 0xDDE2E9}), skin = a.surface({Material::SOFT, 0xB9BFC9}), helmet = a.surface({Material::PAINT, 0xFFFFFF});
        const int tail = a.surface({Material::TAIL, 0xB01A16}), lamp = a.surface({Material::HEAD, 0xE4EAF2}), pedal = a.surface({Material::METAL, 0x6D747C, 3});
        const Field trunk = [&](V3 p) {
            const V3 q{p.x, p.y, std::fabs(p.z)};
            float d = riderTrunk({hip.x, hip.y + 0.02f, 0}, chest, shoulder)(p);
            d = smin(d, limb(q, shoulder, elbow, 0.066f, 0.048f), 0.03f);
            return smin(d, limb(q, elbow, hand, 0.047f, 0.036f), 0.02f);
        };
        const Field skull = [&](V3 p) { return smin(smin(ellipsoid(p, head, {0.100f, 0.104f, 0.082f}), ellipsoid(p, head + V3{0.030f, -0.065f, 0}, {0.074f, 0.068f, 0.060f}), 0.05f), limb(p, {0.035f, 1.37f, 0}, {0.085f, 1.49f, 0}, 0.070f, 0.058f), 0.04f); };
        const Field shell = [&](V3 p) { return smax(ellipsoid(p, head + V3{-0.012f, 0.040f, 0}, {0.142f, 0.118f, 0.105f}), head.y + 0.020f - p.y, 0.02f); };
        addForms(a, {{trunk, {-0.44f, 0.78f, 0}, {0.48f, 1.48f, 0.33f}, jacket, 2000},
                     {skull, {-0.03f, 1.30f, 0}, {0.26f, 1.74f, 0.12f}, skin, 420},
                     {shell, {-0.08f, 1.55f, 0}, {0.28f, 1.78f, 0.14f}, helmet, 420}}, fine);
        const int k = fine ? 8 : 5;
        const V3 bb = crank, seat{-0.245f, 0.80f, 0}, top{0.335f, 0.86f, 0}, low{0.375f, 0.73f, 0}, rear{-0.545f, 0.345f, 0}, front{0.555f, 0.345f, 0};
        a.tube(bb, seat, 0.019f, 0.017f, k, frame);
        a.tube({-0.225f, 0.74f, 0}, top, 0.017f, 0.017f, k, frame);
        a.tube(bb, low, 0.021f, 0.021f, k, frame);
        a.tube(top, low, 0.023f, 0.023f, k, frame);
        for (const float side : {-1.0f, 1.0f}) {
            a.tube(bb, {rear.x, rear.y, side * 0.055f}, 0.012f, 0.010f, 5, frame);
            a.tube({-0.215f, 0.72f, 0}, {rear.x, rear.y, side * 0.055f}, 0.010f, 0.009f, 5, frame);
            a.tube({0.385f, 0.70f, side * 0.035f}, {front.x, front.y, side * 0.050f}, 0.013f, 0.010f, 5, frame);
            a.tube({0.345f, 0.975f, 0}, {0.375f, 1.005f, side * 0.26f}, 0.013f, 0.014f, 5, dark);
            // Crank arms and pedals turn as one part.
            a.tube({crank.x, crank.y, side * 0.055f}, {crank.x + side * kCrank, crank.y, side * 0.075f}, 0.012f, 0.010f, 5, pedal);
            a.pillow({crank.x + side * kCrank - 0.045f, crank.y - 0.010f, std::min(side * 0.075f, side * 0.165f)},
                     {crank.x + side * kCrank + 0.045f, crank.y + 0.010f, std::max(side * 0.075f, side * 0.165f)}, 0.008f, 1, pedal);
        }
        a.tube({top.x, top.y, 0}, {0.340f, 0.985f, 0}, 0.017f, 0.015f, 6, dark);
        a.tube(seat, {-0.262f, 0.865f, 0}, 0.014f, 0.014f, 6, dark);
        a.pillow({-0.40f, 0.855f, -0.075f}, {-0.13f, 0.905f, 0.075f}, 0.024f, 2, dark);
        a.tube({crank.x, crank.y, 0.045f}, {crank.x, crank.y, 0.052f}, 0.090f, 0.090f, fine ? 16 : 8, pedal);
        a.pillow({-0.300f, 0.735f, -0.030f}, {-0.270f, 0.785f, 0.030f}, 0.010f, 1, tail);
        a.pillow({0.400f, 0.905f, -0.030f}, {0.440f, 0.955f, 0.030f}, 0.012f, 1, lamp);
        for (size_t b = 4; b + 1 < m.bones.size(); b += 2) {
            const float side = m.bones[b].side;
            const int upper = a.surface({Material::SOFT, 0x767E8A, static_cast<uint8_t>(b)}), lower = a.surface({Material::SOFT, 0x767E8A, static_cast<uint8_t>(b + 1)});
            const int shoe = a.surface({Material::MATTE, 0x2A2D32, static_cast<uint8_t>(b + 1)});
            const V3 foot = ankle(side);
            addLimb(a, {hip.x, hip.y, hip.z * side}, knee(side), 0.094f, 0.062f, upper, fine);
            addLimb(a, knee(side), foot, 0.061f, 0.040f, lower, fine);
            addLimb(a, foot + V3{-0.035f, -0.035f, 0}, foot + V3{0.135f, -0.048f, 0}, 0.040f, 0.033f, shoe, fine);
        }
        for (uint8_t b = 1; b < 3; ++b) addThinWheel(a, m.bones[b], b, 0.042f, 0.036f, fine ? 14 : 0, 0.0035f, fine ? 32 : 16, false);
    });
}

/// Bones: thigh, shin, arm and forearm of the left side, then of the right side.
inline Model person() {
    Model m;
    m.size = {0.50f, 1.75f, 0.56f};
    m.bones = {Bone{}};
    const V3 hip{0, 0.915f, 0.092f}, knee{0.012f, 0.495f, 0.098f}, ankle{-0.012f, 0.085f, 0.100f};
    const V3 shoulder{-0.012f, 1.415f, 0.195f}, elbow{-0.022f, 1.130f, 0.240f}, hand{0.030f, 0.870f, 0.250f};
    const auto on = [](V3 p, float side) { return V3{p.x, p.y, p.z * side}; };
    for (const float side : {-1.0f, 1.0f}) {
        const auto first = static_cast<uint8_t>(m.bones.size());
        m.bones.push_back(legBone(Joint::THIGH, on(hip, side), side, 0));
        m.bones.push_back(legBone(Joint::SHIN, on(knee, side), side, first));
        m.bones.push_back(legBone(Joint::ARM, on(shoulder, side), side, 0));
        m.bones.push_back(legBone(Joint::FOREARM, on(elbow, side), side, static_cast<uint8_t>(first + 2)));
    }
    return finishModel("person", m, [&](Assembly& a, bool fine) {
        const int jacket = a.surface({Material::SOFT, 0xE3E7ED}), skin = a.surface({Material::SOFT, 0xC3C8D0});
        const Field coat = [&](V3 p) {
            const V3 q{p.x, p.y, std::fabs(p.z)};
            const auto half = [&p](float side) {
                const V3 h{p.x, p.y, side * p.z};
                return smin(limb(h, {0, 0.86f, 0.062f}, {0, 1.10f, 0.050f}, 0.136f, 0.112f), limb(h, {0, 1.10f, 0.050f}, {-0.005f, 1.31f, 0.075f}, 0.112f, 0.116f), 0.06f);
            };
            float d = smin(half(1), half(-1), 0.16f);                 // both halves melt into one back
            d = smin(d, limb(q, {-0.008f, 1.395f, 0.02f}, {shoulder.x, shoulder.y - 0.005f, 0.172f}, 0.088f, 0.070f), 0.08f);
            return smax(d, 0.800f - p.y, 0.03f);
        };
        const Field skull = [](V3 p) {
            const float neck = limb(p, {-0.012f, 1.40f, 0}, {0.000f, 1.54f, 0}, 0.066f, 0.058f);
            const float jaw = ellipsoid(p, {0.035f, 1.578f, 0}, {0.076f, 0.070f, 0.062f});
            return smin(smin(ellipsoid(p, {0.008f, 1.648f, 0}, {0.104f, 0.104f, 0.082f}), jaw, 0.05f), neck, 0.04f);
        };
        addForms(a, {{coat, {-0.18f, 0.74f, 0}, {0.18f, 1.54f, 0.28f}, jacket, 1500},
                     {skull, {-0.12f, 1.38f, 0}, {0.16f, 1.78f, 0.12f}, skin, 500}}, fine);
        for (size_t b = 1; b < m.bones.size(); b += 4) {
            const float side = m.bones[b].side;
            const auto surface = [&](uint32_t color, size_t bone, Material material = Material::SOFT) { return a.surface({material, color, static_cast<uint8_t>(bone)}); };
            addLimb(a, on(hip, side), on(knee, side), 0.092f, 0.064f, surface(0x7C8490, b), fine);
            addLimb(a, on(knee, side), on(ankle, side), 0.063f, 0.043f, surface(0x7C8490, b + 1), fine);
            addLimb(a, on({-0.045f, 0.050f, 0.100f}, side), on({0.140f, 0.040f, 0.108f}, side), 0.045f, 0.038f, surface(0x2A2D32, b + 1, Material::MATTE), fine);
            addLimb(a, on(shoulder, side), on(elbow, side), 0.066f, 0.049f, surface(0xE3E7ED, b + 2), fine);
            addLimb(a, on(elbow, side), on(hand, side), 0.048f, 0.036f, surface(0xE3E7ED, b + 3), fine);
            addLimb(a, on(hand, side), on(hand + V3{0.02f, -0.07f, 0}, side), 0.038f, 0.030f, surface(0xC3C8D0, b + 3), fine);
        }
    });
}

} // namespace miles::view::build

#endif // MILES_TOOLS_VIEW_OTHERS_HPP
