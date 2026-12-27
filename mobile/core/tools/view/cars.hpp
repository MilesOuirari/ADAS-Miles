#ifndef MILES_TOOLS_VIEW_CARS_HPP
#define MILES_TOOLS_VIEW_CARS_HPP

/**
 * @file cars.hpp
 * @brief The own car and the neutral car and van of other road users.
 *
 * A body is the space below, behind and between smooth curves: deck height along
 * the car, half width over height, front and rear face. The cabin is a second
 * body of the same kind. None of them copies a real product.
 */

#include "assembly.hpp"

#include <cstdio>

namespace miles::view::build {

struct CarShape {
    float x_rear, x_front;            ///< Extent, for the grid
    float height, half_width;
    Curve deck;                       ///< x -> height of the lower body on the middle line
    Curve roof;                       ///< x -> height of the cabin
    Curve plan;                       ///< x -> greatest half width of the lower body
    Curve section;                    ///< y -> share of it at this height
    Curve cabin_half;                 ///< y -> half width of the cabin
    Curve cabin_plan;                 ///< x -> share of it
    Curve rear_face, front_face;      ///< y -> x
    float front_axle, rear_axle, wheel_radius, arch;
    float front_fender, rear_fender;  ///< Bulges above the wheels [m]
    float deck_crown = 0.035f, roof_crown = 0.055f;
};

/// Distance-like values of the single faces; negative inside.
struct CarFaces { float top, side, front, rear, roof, cabin_side, body, cabin, all; };

inline CarFaces faces(const CarShape& c, V3 p) {
    const float z = std::fabs(p.z), r = z / c.half_width;
    const auto bump = [](float v, float centre, float spread) { const float t = (v - centre) / spread; return std::exp(-t * t); };
    CarFaces f;
    const float deck = c.deck(p.x) - c.deck_crown * r * r
                     + c.front_fender * bump(z, 0.77f * c.half_width, 0.17f) * bump(p.x, c.front_axle, 0.62f)
                     + c.rear_fender * bump(z, 0.84f * c.half_width, 0.17f) * bump(p.x, c.rear_axle, 0.75f);
    f.top = p.y - deck;
    const auto lip = [&](float axle_x) {      // the metal rolls out a little around the wheels
        const float d = std::hypot(p.x - axle_x, p.y - c.wheel_radius) - c.arch;
        return 0.018f * bump(d, 0.02f, 0.07f);
    };
    f.side = z - c.plan(p.x) * c.section(p.y) - lip(c.front_axle) - lip(c.rear_axle);
    const float corner = 0.07f * r * r + 0.17f * std::pow(r, 7.0f);
    f.rear  = c.rear_face(p.y) + 0.75f * corner - p.x;
    f.front = p.x - (c.front_face(p.y) - 1.25f * corner);
    f.body = smax(smax(f.top, f.side, 0.11f), smax(f.front, f.rear, 0.05f), 0.13f);
    f.body = smax(f.body, 0.20f - p.y, 0.08f);
    f.roof = p.y - (c.roof(p.x + 0.16f * z * z * (p.x > 0 ? 1.0f : -0.6f)) - c.roof_crown * z * z / 0.36f);
    f.cabin_side = z - c.cabin_half(p.y) * c.cabin_plan(p.x);
    f.cabin = std::max({smax(smax(f.roof, f.cabin_side, 0.13f), f.rear + 0.02f, 0.08f), 0.70f - p.y, f.front + 0.03f});
    f.all = smin(f.body, f.cabin, 0.05f);
    for (const float x : {c.front_axle, c.rear_axle}) {
        const float well = std::max(std::hypot(p.x - x, p.y - c.wheel_radius) - c.arch, c.half_width - 0.34f - z);
        f.all = smax(f.all, -well, 0.02f);
    }
    return f;
}

/// Meshes one half of a shape without details, reduces it and adds the other half.
/// `triangles` counts both halves, `longest` limits the length of an edge [m].
inline void addSkin(Assembly& out, const Field& shape, V3 lo, V3 hi, float cell, size_t triangles, float longest, int surface) {
    lo.z = -2 * cell;
    Solid m = extract(shape, lo, hi, cell);
    cut(m, shape, [](V3 p) { return p.z; }, -1);
    drop(m, -1);
    for (V3& p : m.p) if (std::fabs(p.z) < 0.0016f) p.z = 0;
    simplify(m, shape, triangles / 2, longest);
    mirror(m);
    for (int& s : m.s) s = surface;
    out.solid(m, shape);
}

// ─── Rays that place details on a body ─────────────────────────────────────

inline Ray fromSide(float x, float y) { return {{x, y, 1.6f}, {0, 0, -1}}; }
inline Ray fromTop(float x, float z)  { return {{x, 2.6f, z}, {0, -1, 0}}; }
/// Towards an upright axis at x = `centre`; angle 0 is the rear, positive to the right.
inline Ray fromRear(float centre, float a, float y) { return {{centre - 2.4f * std::cos(a), y, 2.4f * std::sin(a)}, {std::cos(a), 0, -std::sin(a)}}; }
inline Ray fromFront(float centre, float a, float y) { return {{centre + 2.4f * std::cos(a), y, 2.4f * std::sin(a)}, {-std::cos(a), 0, -std::sin(a)}}; }

/// Dark lining of a wheel arch: covers the cut in the body and hides the inside.
inline void addWell(Assembly& out, const Field& shape, float x, float y, float radius, float inner, int segments, int surface) {
    for (const float side : {-1.0f, 1.0f}) {
        std::vector<V3> edge;
        for (int k = 0; k <= segments; ++k) {
            const float a = kPi * (-0.20f + 1.40f * static_cast<float>(k) / static_cast<float>(segments));
            const V2 d{std::cos(a), std::sin(a)};
            V3 rim = fromSide(x + (radius + 0.030f) * d.x, y + (radius + 0.030f) * d.y).from;
            if (!trace(shape, {rim, {0, 0, -1}}, rim)) rim.z = inner + 0.1f;
            edge.push_back({x + (radius - 0.006f) * d.x, y + (radius - 0.006f) * d.y, std::max(rim.z - 0.022f, inner)});
        }
        const V3 hub{x, y, side * inner};
        for (size_t k = 0; k + 1 < edge.size(); ++k) {
            const V3 a{edge[k].x, edge[k].y, side * edge[k].z}, b{edge[k + 1].x, edge[k + 1].y, side * edge[k + 1].z};
            const V3 a0{a.x, a.y, hub.z}, b0{b.x, b.y, hub.z};
            const V3 na = normalize(V3{x - a.x, y - a.y, 0}), nb = normalize(V3{x - b.x, y - b.y, 0}), nz{0, 0, side};
            if (side > 0) { out.quad({}, a, a0, b0, b, na, na, nb, nb, surface); out.triangle({}, hub, a0, b0, nz, surface); }
            else          { out.quad({}, a, b, b0, a0, na, nb, nb, na, surface); out.triangle({}, hub, b0, a0, nz, surface); }
        }
    }
}

/// Alloy wheel; `inner` is the side towards the car, seen from outside at +z or -z.
inline void addWheel(Assembly& out, V3 hub, float radius, float width, float side, int spokes, int segments,
                     int tyre, int rim, int dark) {
    M4 place = translation(hub);
    if (side < 0) place = place * rotationHeading(kPi);
    const float r = radius, w = 0.5f * width, in = 0.76f * r;
    out.lathe({{in, -w}, {r * 0.95f, -w}, {r, -w * 0.72f}, {r, w * 0.72f}, {r * 0.95f, w}, {in + 0.012f, w}, {in, w * 0.90f}}, {}, segments, tyre, place);
    out.lathe({{in, w * 0.90f}, {in - 0.018f, w * 0.80f}, {in - 0.03f, w * 0.15f}}, {}, segments, rim, place);
    out.lathe({{in - 0.03f, w * 0.15f}, {0.0f, w * 0.15f}}, {}, segments, dark, place);
    for (int k = 0; k < spokes; ++k) {
        const M4 turn = place * rotationZ(2 * kPi * static_cast<float>(k) / static_cast<float>(spokes));
        const float a = 0.030f * r / 0.35f, b = 0.021f * r / 0.35f, z0 = w * 0.62f, z1 = w * 0.80f, back = w * 0.2f;
        const V3 p0{0.05f, -a, z0}, p1{0.05f, a, z0}, q0{in, -b, z1}, q1{in, b, z1};
        const V3 face = normalize(cross(q0 - p0, p1 - p0));
        out.quad(turn, p0, q0, q1, p1, face, face, face, face, rim);
        out.quad(turn, {0.05f, -a, back}, {in, -b, back}, q0, p0, {0, -1, 0}, {0, -1, 0}, {0, -1, 0}, {0, -1, 0}, rim);
        out.quad(turn, {in, b, back}, {0.05f, a, back}, p1, q1, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}, rim);
    }
    out.lathe({{0.20f * r, w * 0.5f}, {0.17f * r, w * 0.72f}, {0.0f, w * 0.74f}}, {}, std::max(8, segments / 2), rim, place);
}

inline void addCarBones(Model& m, float front_axle, float rear_axle, float radius, float track) {
    m.bones = {Bone{}};
    for (const float x : {front_axle, rear_axle}) for (const float side : {-1.0f, 1.0f}) {
        Bone b;
        b.pivot  = {x, radius, side * track};
        b.radius = radius;
        b.joint  = x == front_axle ? Joint::STEERED_WHEEL : Joint::WHEEL;
        b.side   = static_cast<int8_t>(side);
        m.bones.push_back(b);
    }
}

/// Half width of glass that looks upwards; `frame` metres of paint remain up to the side windows.
inline float glassHalf(const CarShape& c, float x, float frame) {
    float w = 0.6f;
    for (int i = 0; i < 6; ++i) w = c.cabin_half(c.roof(x) - c.roof_crown * w * w / 0.36f) * c.cabin_plan(x) - frame;
    return w;
}

// ─── Own car: low four-door coupe ──────────────────────────────────────────

inline const CarShape& ownShape() {
    static const CarShape c{
        -2.42f, 2.42f, 1.42f, 0.96f,
        /* deck  */ {{-2.40f, 1.010f}, {-2.28f, 1.030f}, {-2.0f, 1.030f}, {-1.2f, 1.015f}, {0.0f, 0.975f}, {0.9f, 0.950f}, {1.3f, 0.915f}, {1.7f, 0.855f}, {2.05f, 0.770f}, {2.30f, 0.670f}, {2.42f, 0.600f}},
        /* roof  */ {{-2.35f, 0.960f}, {-2.05f, 1.045f}, {-1.6f, 1.185f}, {-1.1f, 1.315f}, {-0.6f, 1.392f}, {-0.1f, 1.418f}, {0.25f, 1.390f}, {0.60f, 1.275f}, {0.90f, 1.120f}, {1.20f, 0.955f}, {1.40f, 0.840f}},
        /* plan  */ {{-2.42f, 0.905f}, {-1.9f, 0.940f}, {-1.40f, 0.962f}, {-0.6f, 0.940f}, {0.2f, 0.930f}, {0.8f, 0.936f}, {1.45f, 0.952f}, {1.9f, 0.925f}, {2.42f, 0.86f}},
        /* sect. */ {{0.18f, 0.905f}, {0.32f, 0.945f}, {0.46f, 0.965f}, {0.62f, 0.990f}, {0.74f, 1.0f}, {0.84f, 0.985f}, {0.94f, 0.950f}, {1.06f, 0.890f}},
        /* cabin */ {{0.70f, 0.890f}, {0.92f, 0.845f}, {1.05f, 0.795f}, {1.20f, 0.715f}, {1.32f, 0.640f}, {1.42f, 0.565f}},
        /* c.pl. */ {{-2.35f, 0.74f}, {-1.7f, 0.86f}, {-1.0f, 0.965f}, {-0.2f, 1.0f}, {0.6f, 0.985f}, {1.4f, 0.93f}},
        /* rear  */ {{0.18f, -2.16f}, {0.36f, -2.285f}, {0.56f, -2.345f}, {0.74f, -2.345f}, {0.88f, -2.335f}, {0.96f, -2.360f}, {1.04f, -2.405f}},
        /* front */ {{0.18f, 2.24f}, {0.36f, 2.36f}, {0.52f, 2.385f}, {0.66f, 2.345f}, {0.82f, 2.20f}},
        1.47f, -1.44f, 0.360f, 0.405f, 0.050f, 0.055f};
    return c;
}

inline Model ownCar() {
    const CarShape& c = ownShape();
    Model model;
    model.size = {4.78f, 1.42f, 1.92f};
    addCarBones(model, c.front_axle, c.rear_axle, c.wheel_radius, 0.835f);

    const Field body = [&c](V3 p) { return faces(c, p).all; };
    const Field pods = [](V3 p) {
        const float z = std::fabs(p.z);
        return smin(ellipsoid({p.x + 0.25f * (z - 1.0f), p.y, z}, {0.74f, 1.020f, 0.985f}, {0.105f, 0.066f, 0.115f}),
                    limb({p.x, p.y, z}, {0.76f, 0.965f, 0.80f}, {0.75f, 1.000f, 0.94f}, 0.030f, 0.026f), 0.03f);
    };
    const auto window_top = [&c](float x) { return c.roof(x + 0.055f) - 0.125f; };
    const auto window_low = [&c](float x) {      // just above the bulge of the rear wing
        const float t = (x - c.rear_axle) / 0.75f;
        return c.deck(x) + 0.010f + c.rear_fender * std::exp(-t * t);
    };

    for (int lod = 0; lod < 2; ++lod) {
        const bool fine = lod == 0;
        const auto n = [fine](int near, int far) { return fine ? near : far; };
        Assembly a;
        const int paint  = a.surface({Material::PAINT, 0xFFFFFF});
        const int glass  = a.surface({Material::GLASS, 0x0E1319});
        const int black  = a.surface({Material::GLASS, 0x090B0E});
        const int trim   = a.surface({Material::MATTE, 0x15171A});
        const int seam   = a.surface({Material::MATTE, 0x08090B});
        const int tail   = a.surface({Material::TAIL, 0xC01713});
        const int head   = a.surface({Material::HEAD, 0xEDF3FA});
        const int plate  = a.surface({Material::MATTE, 0xD6D9DB});
        const int dark   = a.surface({Material::MATTE, 0x050506});

        addSkin(a, body, {-2.55f, 0.1f, 0}, {2.55f, 1.55f, 1.15f}, fine ? 0.02f : 0.035f, fine ? 13000 : 2600, fine ? 0.16f : 0.35f, paint);
        addSkin(a, pods, {0.4f, 0.85f, 0}, {1.0f, 1.15f, 1.2f}, fine ? 0.012f : 0.025f, fine ? 700 : 160, 0.2f, paint);

        // One dark glass surface from the windscreen over the roof to the rear window.
        a.patch(body, n(64, 24), n(26, 10), [&](float u, float v) {
            const float t = 2 * v - 1, across = 0.55f * std::fabs(t);
            const float x = mix(-1.955f + 0.20f * across * across, 1.115f - 0.42f * across * across, u);
            return fromTop(x, t * glassHalf(c, x, 0.105f));
        }, glass, 0.0035f, false);
        // Side windows, tapering to a point behind the rear door.
        a.patch(body, n(40, 14), n(8, 3), [&](float u, float v) {
            const float x = mix(-1.60f, 0.905f, u);
            const float lo = window_low(x), hi = std::max(window_top(x), lo);
            return fromSide(x, mix(lo, hi, v));
        }, glass);
        a.band(body, 6, [&](float t) { return fromSide(-0.36f + 0.03f * t, mix(window_low(-0.36f), window_top(-0.33f), t)); }, 0.055f, black, 0.005f);

        // Rear: a thin lamp over the full width in a black panel.
        const auto lamp_line = [](float a_, float d) { return fromRear(-1.25f, a_, 0.880f + 0.022f * a_ * a_ + d); };
        a.patch(body, n(56, 20), 4, [&](float u, float v) {
            const float b = mix(-0.86f, 0.86f, u);
            return lamp_line(b, mix(-1.0f, 1.0f, v) * mix(0.030f, 0.047f, smoothstep(0.25f, 0.75f, std::fabs(b))));
        }, black, 0.003f, false);
        a.patch(body, n(56, 20), 3, [&](float u, float v) {
            const float b = mix(-0.835f, 0.835f, u);
            return lamp_line(b, mix(-1.0f, 1.0f, v) * mix(0.0085f, 0.026f, smoothstep(0.36f, 0.62f, std::fabs(b))));
        }, tail, 0.0065f, false);
        a.patch(body, 10, 1, [&](float u, float v) { return fromRear(-1.25f, mix(-0.17f, 0.17f, u), mix(1.012f, 1.026f, v)); }, tail, 0.004f, false);

        // Number plate and lower rear.
        a.patch(body, 10, 3, [&](float u, float v) { return fromRear(-1.25f, mix(-0.250f, 0.250f, u), mix(0.530f, 0.652f, v)); }, dark, 0.004f, false);
        a.patch(body, 10, 3, [&](float u, float v) { return fromRear(-1.25f, mix(-0.238f, 0.238f, u), mix(0.537f, 0.645f, v)); }, plate, 0.007f, false);
        a.patch(body, n(40, 16), 5, [&](float u, float v) {
            const float b = mix(-1.02f, 1.02f, u);
            return fromRear(-1.25f, b, mix(0.200f, 0.405f - 0.05f * smoothstep(0.35f, 0.95f, std::fabs(b)), v));
        }, trim, 0.004f, false);
        for (const float side : {-1.0f, 1.0f})
            a.patch(body, 5, 1, [&](float u, float v) { return fromRear(-1.25f, side * mix(0.54f, 0.72f, u), mix(0.418f, 0.438f, v)); }, tail, 0.004f, false);

        // Front: slim lamps, low intake.
        a.patch(body, 14, 3, [&](float u, float v) { return fromFront(0.9f, mix(0.30f, 0.72f, u), 0.660f + 0.045f * u + mix(-0.032f, 0.030f, v)); }, black, 0.003f);
        a.patch(body, 14, 2, [&](float u, float v) { return fromFront(0.9f, mix(0.325f, 0.70f, u), 0.670f + 0.045f * u + mix(-0.010f, 0.010f, v)); }, head, 0.006f);
        a.patch(body, n(20, 10), 4, [&](float u, float v) {
            const float b = mix(-0.44f, 0.44f, u);
            return fromFront(0.9f, b, mix(0.275f, 0.455f - 0.30f * b * b, v));
        }, trim, 0.004f, false);

        // Sill between the wheels.
        a.patch(body, 14, 2, [&](float u, float v) { return fromSide(mix(-0.98f, 1.01f, u), mix(0.212f, 0.292f, v)); }, trim, 0.004f);
        for (const float x : {c.front_axle, c.rear_axle}) addWell(a, body, x, c.wheel_radius, c.arch, 0.60f, n(24, 12), dark);

        // Gaps around doors, bonnet and boot lid.
        if (fine) {
            const float gap = 0.008f, lift = 0.0032f;
            a.band(body, 14, [&](float t) { return fromSide(0.960f + 0.02f * t, mix(0.31f, 0.950f, t)); }, gap, seam, lift);
            a.band(body, 14, [&](float t) { return fromSide(-0.350f, mix(0.31f, 0.975f, t)); }, gap, seam, lift);
            a.band(body, 14, [&](float t) { return fromSide(-1.205f + 0.16f * std::pow(1 - t, 1.6f), mix(0.56f, 1.035f, t)); }, gap, seam, lift);
            a.band(body, 20, [&](float t) { return fromTop(mix(1.22f, 2.13f, t), 0.700f - 0.10f * t - 0.06f * t * t); }, gap, seam, lift);
            a.band(body, 12, [&](float t) { return fromTop(mix(-2.29f, -1.97f, t), 0.665f - 0.035f * t); }, gap, seam, lift);
            a.band(body, 24, [&](float t) { return fromRear(-1.25f, mix(-0.62f, 0.62f, t), 0.702f + 0.010f * std::cos(5.0f * t - 2.5f)); }, gap, seam, lift, false);
            for (const float side : {-1.0f, 1.0f})
                a.band(body, 5, [&](float t) { return fromRear(-1.25f, side * mix(0.62f, 0.655f, t), mix(0.702f, 0.825f, t)); }, gap, seam, lift, false);
            // Flush door handles.
            for (const float x : {0.06f, -0.98f})
                a.patch(body, 6, 1, [&, x](float u, float v) { return fromSide(x - 0.19f * u, mix(0.842f, 0.862f, v)); }, seam, 0.004f);
        }
        a.block({-2.0f, 0.215f, -0.70f}, {2.0f, 0.23f, 0.70f}, trim);

        for (size_t b = 1; b < model.bones.size(); ++b) {
            const uint8_t bone = static_cast<uint8_t>(b);
            const int tyre = a.surface({Material::MATTE, 0x141518, bone}), rim = a.surface({Material::METAL, 0xAEB4BB, bone});
            const int disc = a.surface({Material::MATTE, 0x0B0C0E, bone});
            addWheel(a, model.bones[b].pivot, c.wheel_radius, 0.235f, model.bones[b].side, 10, n(28, 14), tyre, rim, disc);
        }
        const RayTree rays = a.rays();
        model.lods[lod] = a.pack(rays);
        if (fine) model.shadow = Assembly::groundShadow(rays, model.size);
        std::printf("own car, detail %d: %zu triangles, %zu vertices\n", lod, a.triangles(), model.lods[lod].vertices.size());
    }
    return model;
}

// ─── Other road users: neutral shapes with few details ─────────────────────

struct CarDetails {
    V3    size;
    float window_rear, window_front;      ///< Side windows, x
    float belt, frame;                    ///< Their lower edge; paint between them and the roof
    float screen_front, screen_rear;      ///< Windscreen, x
    float back_low, back_high, back_half; ///< Rear window: heights and half angle
    float lamp_low, lamp_high, lamp_inner, lamp_outer;   ///< Rear lamps, angles
    float plate, front_lamp;              ///< Heights
    float mirror_x;
};

inline Model trafficCar(const char* name, const CarShape& c, const CarDetails& d) {
    Model model;
    model.size = d.size;
    const float track = c.half_width - 0.125f;
    addCarBones(model, c.front_axle, c.rear_axle, c.wheel_radius, track);
    const float axis = c.x_rear + 1.15f, nose = c.x_front - 1.5f;       // upright axes for details on the rounded ends

    const Field body = [&c](V3 p) { return faces(c, p).all; };
    const Field pods = [&](V3 p) {
        const float z = std::fabs(p.z), out = c.half_width + 0.035f;
        return smin(ellipsoid({p.x + 0.25f * (z - out), p.y, z}, {d.mirror_x, d.belt + 0.075f, out}, {0.095f, 0.085f, 0.115f}),
                    limb({p.x, p.y, z}, {d.mirror_x + 0.03f, d.belt + 0.02f, out - 0.17f}, {d.mirror_x + 0.01f, d.belt + 0.05f, out - 0.05f}, 0.032f, 0.028f), 0.03f);
    };
    for (int lod = 0; lod < 2; ++lod) {
        const bool fine = lod == 0;
        const auto n = [fine](int near, int far) { return fine ? near : far; };
        Assembly a;
        const int paint = a.surface({Material::PAINT, 0xFFFFFF});
        const int glass = a.surface({Material::GLASS, 0x11161C});
        const int trim  = a.surface({Material::MATTE, 0x1A1D21});
        const int tail  = a.surface({Material::TAIL, 0xB01A16});
        const int head  = a.surface({Material::HEAD, 0xE4EAF2});
        const int plate = a.surface({Material::MATTE, 0xDCDFE1});
        const int dark  = a.surface({Material::MATTE, 0x060607});

        addSkin(a, body, {c.x_rear - 0.15f, 0.1f, 0}, {c.x_front + 0.15f, c.height + 0.15f, c.half_width + 0.2f}, fine ? 0.025f : 0.045f, fine ? 8000 : 1400, fine ? 0.22f : 0.5f, paint);
        addSkin(a, pods, {d.mirror_x - 0.35f, d.belt - 0.1f, 0}, {d.mirror_x + 0.35f, d.belt + 0.25f, c.half_width + 0.3f}, fine ? 0.015f : 0.03f, fine ? 360 : 80, 0.25f, paint);

        a.patch(body, n(16, 7), n(18, 8), [&](float u, float v) {
            const float t = 2 * v - 1, across = 0.6f * std::fabs(t);
            const float x = mix(d.screen_rear, d.screen_front - 0.42f * across * across, u);
            return fromTop(x, t * glassHalf(c, x, 0.095f));
        }, glass, 0.004f, false);
        a.patch(body, n(28, 12), n(9, 4), [&](float u, float v) {
            const float x = mix(d.window_rear + 0.10f * v, d.window_front, u);
            const float lo = d.belt - 0.012f * x, hi = std::max(c.roof(x + 0.05f) - d.frame, lo);
            return fromSide(x, mix(lo, hi, v));
        }, glass, 0.006f);
        a.patch(body, n(18, 8), n(7, 3), [&](float u, float v) {
            const float half = d.back_half * mix(1.0f, 0.86f, v), b = mix(-half, half, u);
            return fromRear(axis, b, mix(d.back_low + 0.03f * std::fabs(b), d.back_high, v));
        }, glass, 0.004f, false);
        if (fine) for (const float x : {mix(d.window_rear, d.window_front, 0.30f), mix(d.window_rear, d.window_front, 0.62f)})
            a.band(body, 4, [&, x](float t) { return fromSide(x + 0.02f * t, mix(d.belt - 0.012f * x, c.roof(x + 0.07f) - d.frame, t)); }, 0.055f, trim, 0.008f);

        a.patch(body, n(9, 4), n(4, 2), [&](float u, float v) {
            const float b = mix(d.lamp_inner, d.lamp_outer, u);
            return fromRear(axis, b, mix(d.lamp_low + 0.050f * (1 - u), d.lamp_high - 0.012f * (1 - u), v));
        }, tail, 0.005f);
        a.patch(body, 6, 2, [&](float u, float v) { return fromRear(axis, mix(-0.24f, 0.24f, u), mix(d.plate - 0.072f, d.plate + 0.072f, v)); }, trim, 0.005f, false);
        a.patch(body, 6, 2, [&](float u, float v) { return fromRear(axis, mix(-0.215f, 0.215f, u), mix(d.plate - 0.052f, d.plate + 0.052f, v)); }, plate, 0.009f, false);
        a.patch(body, n(40, 22), n(4, 3), [&](float u, float v) {
            const float b = mix(-0.92f, 0.92f, u);
            return fromRear(axis, b, mix(0.200f, 0.44f - 0.04f * std::fabs(b), v));
        }, trim, 0.006f, false);

        a.patch(body, n(8, 4), 2, [&](float u, float v) { return fromFront(nose, mix(0.30f, 0.62f, u), d.front_lamp + 0.05f * u + mix(-0.035f, 0.035f, v)); }, head, 0.005f);
        a.patch(body, n(12, 6), n(4, 2), [&](float u, float v) { return fromFront(nose, mix(-0.40f, 0.40f, u), mix(0.27f, 0.50f, v)); }, trim, 0.004f, false);

        a.patch(body, n(8, 4), 2, [&](float u, float v) { return fromSide(mix(c.rear_axle + c.arch + 0.05f, c.front_axle - c.arch - 0.05f, u), mix(0.215f, 0.325f, v)); }, trim, 0.004f);
        for (const float x : {c.front_axle, c.rear_axle}) addWell(a, body, x, c.wheel_radius, c.arch, c.half_width - 0.36f, n(18, 9), dark);
        a.block({c.x_rear + 0.35f, 0.215f, -0.68f}, {c.x_front - 0.35f, 0.23f, 0.68f}, trim);

        for (size_t b = 1; b < model.bones.size(); ++b) {
            const uint8_t bone = static_cast<uint8_t>(b);
            const int tyre = a.surface({Material::MATTE, 0x17181B, bone}), rim = a.surface({Material::METAL, 0x8F959C, bone});
            const int disc = a.surface({Material::MATTE, 0x0E0F11, bone});
            addWheel(a, model.bones[b].pivot, c.wheel_radius, 0.225f, model.bones[b].side, n(7, 5), n(20, 10), tyre, rim, disc);
        }
        const RayTree rays = a.rays();
        model.lods[lod] = a.pack(rays);
        if (fine) model.shadow = Assembly::groundShadow(rays, model.size);
        std::printf("%s, detail %d: %zu triangles, %zu vertices\n", name, lod, a.triangles(), model.lods[lod].vertices.size());
    }
    return model;
}

/// Compact car with a hatch.
inline Model neutralCar() {
    const CarShape c{
        -2.20f, 2.20f, 1.52f, 0.92f,
        /* deck  */ {{-2.20f, 0.960f}, {-1.6f, 0.985f}, {-0.8f, 0.980f}, {0.3f, 0.965f}, {0.95f, 0.955f}, {1.4f, 0.915f}, {1.8f, 0.850f}, {2.05f, 0.765f}, {2.20f, 0.690f}},
        /* roof  */ {{-2.20f, 1.330f}, {-1.90f, 1.410f}, {-1.4f, 1.475f}, {-0.7f, 1.515f}, {-0.1f, 1.515f}, {0.25f, 1.475f}, {0.60f, 1.345f}, {0.95f, 1.140f}, {1.25f, 0.965f}, {1.45f, 0.850f}},
        /* plan  */ {{-2.20f, 0.880f}, {-1.4f, 0.918f}, {-0.6f, 0.905f}, {0.3f, 0.900f}, {1.35f, 0.915f}, {1.8f, 0.890f}, {2.20f, 0.83f}},
        /* sect. */ {{0.18f, 0.915f}, {0.34f, 0.955f}, {0.50f, 0.975f}, {0.66f, 0.995f}, {0.76f, 1.0f}, {0.88f, 0.982f}, {0.98f, 0.945f}, {1.08f, 0.900f}},
        /* cabin */ {{0.70f, 0.865f}, {0.95f, 0.820f}, {1.10f, 0.775f}, {1.25f, 0.715f}, {1.40f, 0.645f}, {1.52f, 0.575f}},
        /* c.pl. */ {{-2.20f, 0.90f}, {-1.5f, 0.965f}, {-0.7f, 1.0f}, {0.5f, 0.985f}, {1.4f, 0.93f}},
        /* rear  */ {{0.18f, -2.04f}, {0.36f, -2.155f}, {0.56f, -2.190f}, {0.80f, -2.180f}, {0.98f, -2.145f}, {1.15f, -2.040f}, {1.32f, -1.890f}, {1.50f, -1.700f}},
        /* front */ {{0.18f, 2.04f}, {0.36f, 2.15f}, {0.54f, 2.175f}, {0.70f, 2.130f}, {0.84f, 2.02f}},
        1.36f, -1.30f, 0.340f, 0.385f, 0.040f, 0.030f};
    CarDetails d{};
    d.size = {4.40f, 1.52f, 1.84f};
    d.window_rear = -1.72f; d.window_front = 0.86f; d.belt = 1.005f; d.frame = 0.125f;
    d.screen_front = 1.08f; d.screen_rear = 0.24f;
    d.back_low = 1.045f; d.back_high = 1.345f; d.back_half = 0.60f;
    d.lamp_low = 0.825f; d.lamp_high = 0.940f; d.lamp_inner = 0.50f; d.lamp_outer = 0.88f;
    d.plate = 0.665f; d.front_lamp = 0.655f; d.mirror_x = 0.72f;
    return trafficCar("car", c, d);
}

/// Tall body: people carriers, off-roaders and delivery vans.
inline Model neutralVan() {
    const CarShape c{
        -2.45f, 2.45f, 1.95f, 0.98f,
        /* deck  */ {{-2.45f, 1.060f}, {-1.4f, 1.085f}, {0.0f, 1.080f}, {1.1f, 1.070f}, {1.6f, 1.035f}, {2.0f, 0.970f}, {2.30f, 0.865f}, {2.45f, 0.780f}},
        /* roof  */ {{-2.45f, 1.850f}, {-2.0f, 1.900f}, {-1.0f, 1.945f}, {0.1f, 1.945f}, {0.65f, 1.890f}, {1.00f, 1.720f}, {1.35f, 1.420f}, {1.65f, 1.150f}, {1.90f, 0.960f}},
        /* plan  */ {{-2.45f, 0.950f}, {-1.5f, 0.978f}, {-0.6f, 0.968f}, {0.4f, 0.965f}, {1.5f, 0.975f}, {2.0f, 0.950f}, {2.45f, 0.89f}},
        /* sect. */ {{0.18f, 0.925f}, {0.36f, 0.965f}, {0.55f, 0.980f}, {0.75f, 0.998f}, {0.88f, 1.0f}, {1.02f, 0.985f}, {1.12f, 0.955f}, {1.25f, 0.92f}},
        /* cabin */ {{0.70f, 0.930f}, {1.05f, 0.905f}, {1.30f, 0.865f}, {1.55f, 0.805f}, {1.75f, 0.745f}, {1.95f, 0.665f}},
        /* c.pl. */ {{-2.45f, 0.95f}, {-1.5f, 0.99f}, {-0.5f, 1.0f}, {0.8f, 0.985f}, {1.8f, 0.93f}},
        /* rear  */ {{0.18f, -2.30f}, {0.38f, -2.405f}, {0.60f, -2.440f}, {0.95f, -2.435f}, {1.15f, -2.410f}, {1.45f, -2.330f}, {1.75f, -2.225f}, {1.95f, -2.130f}},
        /* front */ {{0.18f, 2.30f}, {0.38f, 2.40f}, {0.62f, 2.425f}, {0.80f, 2.380f}, {0.96f, 2.26f}},
        1.52f, -1.48f, 0.375f, 0.425f, 0.030f, 0.015f};
    CarDetails d{};
    d.size = {4.90f, 1.95f, 1.96f};
    d.window_rear = -2.02f; d.window_front = 1.16f; d.belt = 1.135f; d.frame = 0.185f;
    d.screen_front = 1.50f; d.screen_rear = 0.72f;
    d.back_low = 1.170f; d.back_high = 1.700f; d.back_half = 0.60f;
    d.lamp_low = 0.86f; d.lamp_high = 1.140f; d.lamp_inner = 0.64f; d.lamp_outer = 0.90f;
    d.plate = 0.735f; d.front_lamp = 0.760f; d.mirror_x = 1.02f;
    return trafficCar("van", c, d);
}

} // namespace miles::view::build

#endif // MILES_TOOLS_VIEW_CARS_HPP
