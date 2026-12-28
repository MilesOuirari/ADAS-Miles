#ifndef MILES_VIEW_STREET_SHADERS_HPP
#define MILES_VIEW_STREET_SHADERS_HPP

/**
 * @file street_shaders.hpp
 * @brief GLSL ES 3.00 sources for the ground map and the things beside the road.
 *        They follow the frame block and the colour functions of shaders.hpp.
 */

namespace miles::view::glsl {

/// Place in the field of the ground, 0..1; the samplers are bound by StreetArt.
constexpr const char* kField = R"(
uniform mediump sampler2D u_field;         // shares: road, drivable, paved, seen
vec2 fieldAt(vec2 p) { return vec2(dot(field_col.xy, p) + field_col.z, dot(field_row.xy, p) + field_row.z); }
float insideField(vec2 uv) {
    vec2 e = min(uv, 1.0 - uv);
    return smoothstep(0.0, 0.02, min(e.x, e.y)) * field_col.w;
}
float edgeCubic(vec4 c, float x) { return c.x + x * (c.y + x * (c.z + x * c.w)); }
)";

constexpr const char* kPropVs = R"(
layout(location = 0) in vec4 a_share;      // of width, height, depth, lower edge
layout(location = 1) in vec4 a_metres;     // w = part
layout(location = 2) in vec4 a_normal;     // w = open sky
layout(location = 3) in vec4 i_place;      // x, z, cosine and sine of the direction of the own x axis
layout(location = 4) in vec4 i_size;       // width, height, depth, lower edge
layout(location = 5) in vec4 i_look;       // opacity, certainty, enlargement, for our lane
layout(location = 6) in vec4 i_lamp;       // red, yellow, green, arrow
out highp vec3 v_pos;
out mediump vec4 v_normal;
out highp vec4 v_local;                    // place on the surface and size of the surface [m]
out mediump float v_deep;                  // 0 at the wall that was seen, 1 at the back
flat out int v_part;
flat out mediump vec4 v_look;
flat out mediump vec4 v_lamp;
void main() {
    v_part = int(a_metres.w + 0.5);
    v_deep = a_share.z;
    vec3 m = a_metres.xyz, n = a_normal.xyz;
    if (v_part == 7) { m.xy *= vec2(i_size.x, i_size.y - i_size.w); }
    v_local = vec4(m.xy, i_size.x, i_size.y - i_size.w);
    if (v_part >= 7) {                     // faces lean back when they are looked at from above
        float c = cos(1.05 * street.y), s = sin(1.05 * street.y);
        m = vec3(m.x, c * m.y - s * m.z, s * m.y + c * m.z);
        n = vec3(n.x, c * n.y - s * n.z, s * n.y + c * n.z);
    }
    vec3 p = vec3(a_share.x * i_size.x, a_share.y * i_size.y + a_share.w * i_size.w, a_share.z * i_size.z) + i_look.z * m;
    if (v_part <= 2) {
        bool side = abs(a_normal.x) > 0.5;
        v_local = side ? vec4(a_share.z * i_size.z, p.y, i_size.z, i_size.y) : vec4((a_share.x + 0.5) * i_size.x, p.y, i_size.x, i_size.y);
        if (v_part == 1) v_local = vec4((a_share.x + 0.5) * i_size.x, a_share.z * i_size.z, i_size.x, i_size.z);
    }
    vec2 u = i_place.zw, w = vec2(-i_place.w, i_place.z);
    v_pos    = vec3(i_place.x + u.x * p.x + w.x * p.z, p.y, i_place.y + u.y * p.x + w.y * p.z);
    v_normal = vec4(u.x * n.x + w.x * n.z, n.y, u.y * n.x + w.y * n.z, a_normal.w);
    v_look = i_look;
    v_lamp = i_lamp;
    gl_Position = view_proj * vec4(v_pos, 1.0);
}
)";

constexpr const char* kPropLight = R"(
in highp vec3 v_pos;
in mediump vec4 v_normal;
in highp vec4 v_local;
flat in int v_part;
flat in mediump vec4 v_look;
flat in mediump vec4 v_lamp;
out vec4 frag;
vec3 lit(vec3 albedo, vec3 n, float open) {
    return albedo * (mix(ambient_down.rgb, ambient_up.rgb, 0.5 + 0.5 * n.y) * open + light.rgb * max(dot(n, light_dir.xyz), 0.0) * mix(open, 1.0, 0.5));
}
float farAway() { return 1.0 - exp(-pow(length(v_pos - eye.xyz) / (1.3 * sky_low.w), 1.6)); }
)";

/// Buildings, trees and barriers: large, quiet, and transparent wherever the road lies behind them.
constexpr const char* kVolumeFs = R"(
in mediump float v_deep;
float roadBehind() {
    vec3 d = v_pos - eye.xyz;
    if (d.y > -0.01) return 0.0;
    vec2  q  = eye.xz - d.xz * (eye.y / d.y);
    vec2  uv = fieldAt(q);
    mediump vec4 f = textureLod(u_field, clamp(uv, 0.0, 1.0), 0.0);
    float known = f.r * smoothstep(0.1, 0.5, f.a) * insideField(uv);
    float inner = min(q.y - edgeCubic(left_edge, q.x), edgeCubic(right_edge, q.x) - q.y);
    float lane  = smoothstep(-1.2, 0.2, inner) * (1.0 - smoothstep(0.8 * edge_reach.x, edge_reach.x, q.x)) * road.w;
    return smoothstep(0.15, 0.7, max(known, lane));
}
// Exact box filter of a row of windows: far away they become an even tone.
float rows(float x, float period, float share, float w) {
    vec2 e = vec2(x + 0.5 * w, x - 0.5 * w) / period;
    vec2 i = floor(e) * share + min(fract(e), vec2(share));
    return clamp((i.x - i.y) * period / w, 0.0, 1.0);
}
void main() {
    mediump vec3  n = normalize(v_normal.xyz);
    mediump float a = v_look.x;
    mediump vec3  c;
    if (v_part <= 1) {
        c = lit(building.rgb, n, v_normal.w);
        vec2 w = max(fwidth(v_local.xy), vec2(1e-3));
        // A fine light line along the edges gives the block its shape.
        vec2 e = min(v_local.xy, v_local.zw - v_local.xy);
        if (v_part == 0) e.y = v_local.w - v_local.y;
        vec2 k = clamp((vec2(0.09) - e) / w + 0.5, 0.0, 1.0) * min(vec2(1.0), 0.14 / w);
        // How deep a house is remains a guess: it has no edges at the back and ends softly.
        float seen = 1.0 - smoothstep(0.35, 1.0, v_deep);
        // The same for a house whose foot was hidden: its place is a guess.
        float sure = smoothstep(0.45, 0.90, v_look.y);
        float edge = max(k.x, k.y) * seen * sure;
        if (v_part == 0) {
            // A rhythm of storeys and bays, not a copy of a facade.
            float bays = max(floor(v_local.z / 3.4), 1.0), bay = v_local.z / bays;
            float level = v_local.y - 0.9;
            float panes = rows(v_local.x - 0.29 * bay, bay, 0.42, w.x) * rows(level, 3.1, 0.52, w.y) * step(0.0, level) * step(level, v_local.w - 1.6);
            c *= 1.0 + building.w * panes * (1.0 - street.y) * sure;
            // The upper storeys dissolve: the driver needs the street and not the roofs.
            a *= mix(1.0 - 0.80 * smoothstep(4.0, 15.0, v_local.y), 1.0, street.y);
        }
        c += building_edge.rgb * edge * building_edge.w;
        a *= mix(0.86, 0.94, edge) * mix(mix(0.25, 1.0, seen), 1.0, 0.6 * street.y);
    } else if (v_part == 2) {
        float w = max(fwidth(v_local.y), 1e-3);
        c = lit(barrier.rgb, n, v_normal.w);
        c += building_edge.rgb * building_edge.w * clamp((0.07 - (v_local.w - v_local.y)) / w + 0.5, 0.0, 1.0);
        a *= 0.9;
    } else {
        vec3  v = normalize(eye.xyz - v_pos);
        float nv = clamp(dot(n, v), 0.0, 1.0);
        n = normalize(n + vec3(0.0, 1.2 * street.y, 0.0));       // flat on the map: less relief
        c = lit(v_part == 3 ? tree.rgb : 0.6 * post.rgb, n, mix(v_normal.w, 1.0, 0.7 * street.y));
        // Soft outline: a volume of leaves and not a ball. On the map the trunk would be a dot in the middle.
        a *= v_part == 3 ? mix(mix(0.25, 0.94, smoothstep(0.0, 0.5, nv)), 0.85, street.y) : 1.0 - street.y;
    }
    a *= 1.0 - 0.90 * roadBehind();
    c = mix(c, sky_low.rgb, farAway());
    a *= mix(0.45, 1.0, v_look.y);
    frag = vec4(finish(c) + dither(), a);
}
)";

/// Masts, lamps, signs and traffic lights.
constexpr const char* kPostFs = R"(
float roundedBox(vec2 p, vec2 half_size, float r) {
    vec2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
float segment(vec2 p, vec2 a, vec2 b) {
    vec2 q = p - a, d = b - a;
    return length(q - clamp(dot(q, d) / dot(d, d), 0.0, 1.0) * d);
}
void main() {
    mediump vec3  n = normalize(v_normal.xyz);
    mediump float a = v_look.x * mix(0.45, 1.0, v_look.y);
    mediump vec3  c;
    if (v_part == 9) {                     // front of a traffic light: drawn, so that it is sharp at any size
        vec2  p = vec2(-v_local.x, v_local.y);                 // x to the right for whoever looks at it
        float d = roundedBox(p, vec2(0.25, 0.60), 0.085);
        float w = max(fwidth(p.y), 1e-3);
        a *= clamp(0.5 - d / w, 0.0, 1.0);
        float rim = clamp((d + mix(0.020, 0.040, v_look.w)) / w + 0.5, 0.0, 1.0);
        c = mix(vec3(0.0035, 0.0042, 0.0052), mix(post.rgb * 0.9, vec3(0.85, 0.90, 0.96), v_look.w), rim * mix(0.55, 1.0, v_look.w));
        for (int i = 0; i < 3; ++i) {
            vec2  q  = p - vec2(0.0, 0.365 * float(1 - i));
            float on = i == 0 ? v_lamp.x : i == 1 ? v_lamp.y : v_lamp.z;
            float r  = length(q);
            float disc = clamp((0.148 - r) / w + 0.5, 0.0, 1.0);
            float shape = disc;
            if (v_lamp.w != 0.0) {         // an arrow points left or right
                vec2  t = vec2(q.x * v_lamp.w, q.y);
                float arrow = min(segment(t, vec2(-0.085, 0.0), vec2(0.09, 0.0)), min(segment(t, vec2(0.09, 0.0), vec2(0.015, 0.075)), segment(t, vec2(0.09, 0.0), vec2(0.015, -0.075))));
                shape = clamp((0.026 - arrow) / w + 0.5, 0.0, 1.0);
            }
            vec3 colour = i == 0 ? vec3(1.0, 0.045, 0.030) : i == 1 ? vec3(1.0, 0.46, 0.02) : vec3(0.04, 0.86, 0.36);
            vec3 dark = vec3(0.012, 0.014, 0.017) * (1.0 + 1.6 * smoothstep(0.10, 0.145, r));
            c = mix(c, dark, disc);
            c = mix(c, colour * (0.80 + 0.45 * (1.0 - smoothstep(0.0, 0.13, r))), shape * on);
        }
    } else if (v_part == 8) {
        c = lit(vec3(0.010, 0.012, 0.015), n, v_normal.w);
    } else if (v_part == 7) {              // back or blank front of a sign: what it says is not known
        float d = roundedBox(v_local.xy, 0.5 * v_local.zw, 0.18 * min(v_local.z, v_local.w));
        float w = max(fwidth(v_local.y), 1e-3);
        a *= clamp(0.5 - d / w, 0.0, 1.0);
        c = lit(plate.rgb, n, 1.0) * mix(1.0, plate.w, clamp((d + 0.045) / w + 0.5, 0.0, 1.0));
    } else if (v_part == 6) {
        c = vec3(1.0, 0.86, 0.66) * (0.25 + street.z);
    } else {
        c = lit(post.rgb, n, v_normal.w);
    }
    c = mix(c, sky_low.rgb, farAway() * (v_part == 9 ? 0.3 : 1.0));
    frag = vec4(finish(c), a);
}
)";

} // namespace miles::view::glsl

#endif // MILES_VIEW_STREET_SHADERS_HPP
