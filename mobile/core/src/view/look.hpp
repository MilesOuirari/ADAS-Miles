#ifndef MILES_VIEW_LOOK_HPP
#define MILES_VIEW_LOOK_HPP

/**
 * @file look.hpp
 * @brief Colours and light of the night and the day look, and the paints.
 */

#include "math.hpp"

namespace miles::view {

/// Plain numbers only: two looks are blended member by member.
struct Look {
    V3    sky_top, sky_low;              ///< Linear
    float exposure, haze;                ///< haze: distance at which the ground has faded [m]
    V3    ground; float grid;
    V3    road;                          ///< Surface between known lines
    V3    pool;   float pool_radius;     ///< Light around the own car
    float headlight;
    V3    light;                         ///< Main light
    V3    ambient_up, ambient_down; float reflect;
    V3    box;    float box_side;        ///< Softbox above the road, seen in paint and glass
    V3    traffic;                       ///< Paint of other vehicles
    V3    lead;                          ///< Of the vehicle ahead
    V3    people;                        ///< Clothing
    float shadow;                        ///< Darkness below vehicles
    float mirror;                        ///< Reflection on the road
    float lamps;                         ///< Rear and head lamps switched on
    // The street around: quieter than everything that moves
    V3    pavement, kerb; float gutter;
    V3    apron, green;                  ///< apron: asphalt that goes on behind the edge of our road
    float paint;                         ///< Marks on the road that are not lane lines
    V3    building; float windows;
    V3    building_edge; float edge;
    V3    tree, barrier, post;
    V3    plate; float plate_rim;
    float street_lamps;
    // Display colours
    V3    line;   float line_halo;
    V3    road_edge;                     ///< Where the road ends
    V3    calm;                          ///< Path and distance band without an alert
    V3    caution, critical;
};

inline Look nightLook() {
    Look l{};
    l.sky_top = linear(0x06080C);   l.sky_low = linear(0x1C2532);
    l.exposure = 1.0f;              l.haze = 95.0f;
    l.ground = linear(0x141920);    l.grid = 0.020f;
    l.road = linear(0x1D232C);
    l.pool = linear(0x3A4654, 0.75f); l.pool_radius = 6.5f;
    l.headlight = 0.9f;
    l.light = linear(0xE8F0FF, 0.62f);
    l.ambient_up = linear(0x9FB2CC, 0.62f); l.ambient_down = linear(0x39424F, 0.6f); l.reflect = 1.0f;
    l.box = V3{0.95f, 1.02f, 1.15f}; l.box_side = 0.22f;
    l.traffic = linear(0x8F98A6);   l.lead = linear(0xC9D1DC);
    l.people = linear(0xD6DDE7);
    l.shadow = 0.85f;               l.mirror = 0.30f;     l.lamps = 1.0f;
    l.pavement = linear(0x333C48);  l.kerb = linear(0x707C8B);    l.gutter = 0.40f;
    l.apron = linear(0x252C36);   l.green = linear(0x1A2723);   l.paint = 0.42f;
    l.building = linear(0x566173);  l.windows = -0.22f;
    l.building_edge = linear(0x8FA3BC); l.edge = 0.16f;
    l.tree = linear(0x3F5A50);      l.barrier = linear(0x5A6472); l.post = linear(0x76808D);
    l.plate = linear(0x7C8794);     l.plate_rim = 0.55f;  l.street_lamps = 1.0f;
    l.line = rgb(0xDCE6F2);         l.line_halo = 1.0f;   l.road_edge = rgb(0x8493A6);
    l.calm = rgb(0x3D8BFF);         l.caution = rgb(0xFFB020); l.critical = rgb(0xFF3B30);
    return l;
}

inline Look dayLook() {
    Look l{};
    l.sky_top = linear(0xC9D3DE);   l.sky_low = linear(0xEEF2F6);
    l.exposure = 1.0f;              l.haze = 105.0f;
    l.ground = linear(0xCDD4DC);    l.grid = -0.07f;
    l.road = linear(0xB1B9C3);
    l.pool = V3{0.06f, 0.06f, 0.06f}; l.pool_radius = 7.0f;
    l.headlight = 0.0f;
    l.light = linear(0xFBFBFF, 0.95f);
    l.ambient_up = linear(0xF2F6FB, 0.80f); l.ambient_down = linear(0xB9BEC6, 0.62f); l.reflect = 1.0f;
    l.box = V3{0.82f, 0.88f, 0.96f}; l.box_side = 0.10f;
    l.traffic = linear(0x98A2AF);   l.lead = linear(0xF2F4F7);
    l.people = linear(0x5E6A7A);
    l.shadow = 0.72f;               l.mirror = 0.10f;     l.lamps = 0.25f;
    l.pavement = linear(0xD9DEE4);  l.kerb = linear(0xF7F9FB);    l.gutter = 0.16f;
    l.apron = linear(0xBAC2CB);   l.green = linear(0xC0D0C2);   l.paint = 0.55f;
    l.building = linear(0xC6CDD6);  l.windows = -0.10f;
    l.building_edge = linear(0xFFFFFF); l.edge = 0.25f;
    l.tree = linear(0x9DB8A4);      l.barrier = linear(0xAEB6C0); l.post = linear(0x8C96A3);
    l.plate = linear(0xAAB3BE);     l.plate_rim = 0.70f;  l.street_lamps = 0.0f;
    l.line = rgb(0xFFFFFF);         l.line_halo = 0.0f;   l.road_edge = rgb(0x7E8A98);
    l.calm = rgb(0x1F6FEB);         l.caution = rgb(0xE88A00); l.critical = rgb(0xE0291F);
    return l;
}

inline Look blend(const Look& a, const Look& b, float t) {
    static_assert(sizeof(Look) % sizeof(float) == 0, "Look holds floats only");
    Look r;
    const auto* pa = reinterpret_cast<const float*>(&a);
    const auto* pb = reinterpret_cast<const float*>(&b);
    auto* pr = reinterpret_cast<float*>(&r);
    for (size_t i = 0; i < sizeof(Look) / sizeof(float); ++i) pr[i] = mix(pa[i], pb[i], t);
    return r;
}

struct Paint { unsigned color; float metallic; };
constexpr Paint kPaints[] = {
    {0xC9CED6, 0.75f},   // silver
    {0xF3F4F5, 0.05f},   // white
    {0x0C0E11, 0.35f},   // black
    {0x4A5059, 0.80f},   // graphite
    {0x123A78, 0.70f},   // deep blue
    {0x5F8AAB, 0.60f},   // ice blue
    {0x9C1218, 0.45f},   // red
    {0x12402F, 0.60f},   // dark green
    {0x8F4322, 0.75f},   // copper
    {0xB5A27F, 0.70f},   // sand
};
constexpr int kPaintCount = static_cast<int>(std::size(kPaints));

} // namespace miles::view

#endif // MILES_VIEW_LOOK_HPP
