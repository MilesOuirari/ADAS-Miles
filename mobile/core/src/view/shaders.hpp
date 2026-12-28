#ifndef MILES_VIEW_SHADERS_HPP
#define MILES_VIEW_SHADERS_HPP

/**
 * @file shaders.hpp
 * @brief GLSL ES 3.00 sources. Surfaces are lit in linear light and converted by
 *        finish(); overlays (lines, path, marks) are display colours. Places are
 *        highp, colours mediump: half the arithmetic on phones.
 */

namespace miles::view::glsl {

/// Mirrors FrameData in live_view.cpp.
constexpr const char* kFrame = R"(#version 300 es
precision highp float;
precision highp int;
layout(std140) uniform Frame {
    mat4 view_proj;
    vec4 eye;            // w = detail level
    vec4 ray_x, ray_y, ray_z;   // direction of a picture position: x * ray_x + y * ray_y + ray_z
    vec4 sky_top;        // w = exposure
    vec4 sky_low;        // at the horizon; w = distance at which the ground has faded into it
    vec4 ground;         // w = strength of the grid
    vec4 road;           // surface between known lines; w = how much of it is shown
    vec4 pool;           // light around the own car; w = its radius
    vec4 light_dir;      // towards the main light
    vec4 light;          // colour of the main light
    vec4 ambient_up;     // w = strength of reflections in paint
    vec4 ambient_down;
    vec4 box;            // overhead softbox seen in reflections
    vec4 path;           // curvature, travelled distance, headlight strength, time
    vec4 left_edge;      // cubic of the leftmost and rightmost known line
    vec4 right_edge;
    vec4 edge_reach;     // seen up to, softness
    vec4 field_row;      // place in the ground map: x and y factor, offset; w = how fast a border changes [1/m]
    vec4 field_col;      // w = 1 if there is a map
    vec4 street;         // how far the surroundings step back for an alert, seen from above, street lamps on
    vec4 pavement;
    vec4 kerb;           // w = darkness of the gutter beside it
    vec4 apron;
    vec4 green;
    vec4 building;       // w = contrast of the windows
    vec4 building_edge;  // w = strength
    vec4 tree;
    vec4 barrier;
    vec4 post;
    vec4 plate;          // w = darkness of its border
};
)";

constexpr const char* kColor = R"(
// Keeps hue and saturation up to the shoulder, then rolls off towards white.
mediump vec3 finish(mediump vec3 c) {
    c *= sky_top.w;
    mediump float peak = max(c.r, max(c.g, c.b));
    if (peak > 0.70) {
        mediump float to = 1.0 - 0.09 / (peak - 0.40);
        c = mix(c * (to / peak), vec3(to), 1.0 - 1.0 / (0.18 * (peak - to) + 1.0));
    }
    return pow(max(c, vec3(0.0)), vec3(0.4545));
}
// Breaks up the steps of dark gradients on 8 bit displays.
float dither() { return (fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5) / 255.0; }
)";

// ─── Ground and background in one pass ─────────────────────────────────────

constexpr const char* kFullVs = R"(
out highp vec3 v_ray;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    v_ray = p.x * ray_x.xyz + p.y * ray_y.xyz + ray_z.xyz;
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

constexpr const char* kGroundFs = R"(
in highp vec3 v_ray;
out vec4 frag;

// Exact box filter of thin lines: they fade instead of flickering.
float ticks(float x, float period, float width, float w) {
    vec2 e = (vec2(x + 0.5 * w, x - 0.5 * w) + 0.5 * width) / period;
    vec2 i = floor(e) * width + min(fract(e) * period, vec2(width));
    return clamp((i.x - i.y) / w, 0.0, 1.0);
}
// Position along and beside the driven arc, so that marks on the ground stay where they are in bends.
vec2 alongPath(vec2 p) {
    float k = path.x;
    float q = p.y - 0.5 * k * dot(p, p);
    float d = 2.0 * q / (1.0 + sqrt(max(1.0 - 2.0 * k * q, 0.01)));
    float r = 1.0 / max(1.0 - k * p.y, 0.2);
    float t = clamp(k * p.x * r, -1.5, 1.5);
    return vec2(p.x * r * (1.0 - t * t / 3.0), d);
}

void main() {
    vec3  dir = normalize(v_ray);
    float up  = max(dir.y, 0.0);
    // A soft band of light at the horizon separates road and background.
    mediump vec3 c = mix(sky_low.rgb, sky_top.rgb, 1.0 - exp(-7.0 * up));
    if (dir.y < -0.0005) {
        float t = eye.y / -dir.y;
        vec2  p = eye.xz + t * dir.xz;
        float far = 1.0 - exp(-pow(length(p - eye.xz) / sky_low.w, 1.6));
        mediump vec3 g = ground.rgb;
        vec2  s = alongPath(p);

        // Surface between the outermost known lines.
        float w     = max(fwidth(p.y), 1e-3);
        float inner = min(p.y - edgeCubic(left_edge, p.x), edgeCubic(right_edge, p.x) - p.y);
        float lane  = smoothstep(-0.5 * w, 0.5 * w + 0.02, inner + 0.10) * (1.0 - smoothstep(edge_reach.x * 0.6, edge_reach.x, p.x))
                    * smoothstep(-14.0, -6.0, p.x) * road.w;

        // The map: every border lies where a share crosses one half.
        float known = 0.0;
        if (field_col.w > 0.5) {
            vec2  uv = fieldAt(p);
            vec4  f  = texture(u_field, uv);
            known = smoothstep(0.05, 0.60, f.a) * insideField(uv) * (1.0 - smoothstep(55.0, 82.0, length(p)));
            vec3  wide = max(fwidth(f.rgb), vec3(0.03));         // of a flat place 8 bits show steps
            vec3  is = clamp((f.rgb - 0.5) / wide + 0.5, 0.0, 1.0);
            mediump vec3 k = mix(green.rgb, pavement.rgb, is.b);
            k = mix(k, apron.rgb, is.g);
            // A kerb between road and pavement: the stone catches light, the gutter below it lies in shade.
            float d  = (f.r - 0.5) / field_row.w, wd = wide.r / field_row.w;
            float beside = smoothstep(0.70, 0.95, f.b) * (1.0 - smoothstep(0.35, 0.65, f.g - f.r));
            float stone  = clamp((0.09 - abs(d + 0.09)) / wd + 0.5, 0.0, 1.0) * min(1.0, 0.18 / wd);
            float gutter = exp(-max(d, 0.0) / 0.22) * is.r / (1.0 + 2.0 * wd);
            k = mix(k, road.rgb * (1.0 - kerb.w * gutter * beside), is.r);
            k = mix(k, kerb.rgb, 0.85 * stone * beside * (1.0 - lane));
            k = mix(mix(ground.rgb, road.rgb, is.g), k, 1.0 - 0.65 * street.x);
            g = mix(g, k, known);
        }
        g = mix(g, road.rgb, lane);

        // Grid of 4 m, only where no road is known.
        vec2  m  = vec2(s.x + path.y, s.y - 2.0);
        vec2  fw = max(fwidth(s), vec2(1e-3));
        float grid = max(ticks(m.x, 4.0, 0.05, fw.x) * (1.0 - smoothstep(0.7, 2.2, fw.x)),
                         ticks(m.y, 4.0, 0.05, fw.y) * (1.0 - smoothstep(0.7, 2.2, fw.y)));
        g += ground.w * grid * (1.0 - max(lane, known)) * exp(-length(p) / 38.0);

        vec2  q = (p - vec2(3.0, 0.0)) / vec2(1.5, 1.0) / pool.w;
        g += pool.rgb * exp(-dot(q, q));
        // Own headlights: a wide, weak cone.
        float x = p.x - 1.8, spread = 1.4 + 0.16 * max(x, 0.0);
        float beam = smoothstep(0.0, 7.0, x) * exp(-x / 24.0) * exp(-s.y * s.y / (spread * spread));
        g += pool.rgb * path.z * beam;
        c = mix(g, sky_low.rgb, far);
    }
    frag = vec4(finish(c) + dither(), 1.0);
}
)";

// ─── Models ────────────────────────────────────────────────────────────────

constexpr const char* kModelVs = R"(
layout(location = 0) in vec3  a_pos;
layout(location = 1) in uvec2 a_kind;      // bone, material
layout(location = 2) in vec4  a_normal;
layout(location = 3) in vec4  a_color;
uniform vec4  u_bones[36];                 // three rows for each part
uniform float u_mirror;                    // -1 draws the reflection below the road
out highp vec3 v_pos;
out mediump vec3 v_normal;
out mediump vec4 v_color;
flat out int v_material;
void main() {
    int  b = 3 * int(a_kind.x);
    vec4 p = vec4(a_pos * 0.00025, 1.0);
    v_pos  = vec3(dot(u_bones[b], p), dot(u_bones[b + 1], p), dot(u_bones[b + 2], p));
    // The size of a model is changed by a few percent only: no need for the inverse transpose.
    v_normal = vec3(dot(u_bones[b].xyz, a_normal.xyz), dot(u_bones[b + 1].xyz, a_normal.xyz), dot(u_bones[b + 2].xyz, a_normal.xyz));
    v_color    = vec4(a_color.rgb * a_color.rgb, a_color.a);
    v_material = int(a_kind.y);
    gl_Position = view_proj * vec4(v_pos.x, u_mirror * v_pos.y, v_pos.z, 1.0);
}
)";

constexpr const char* kNothingFs = R"(#version 300 es
precision mediump float;
out vec4 frag;
void main() { frag = vec4(0.0); }
)";

constexpr const char* kModelFs = R"(
in highp vec3 v_pos;
in mediump vec3 v_normal;
in mediump vec4 v_color;
flat in int v_material;
uniform vec4 u_paint;      // linear, w = metallic share
uniform vec4 u_tint;       // clothing; w = opacity
uniform vec4 u_lamps;      // tail, brake, head, extra light on the whole model
uniform float u_mirror;
out vec4 frag;

// What shiny surfaces see: dark floor, bright horizon, a long softbox above the road.
vec3 studio(vec3 r) {
    vec3  c = mix(ambient_down.rgb * 0.6, sky_low.rgb * 1.6 + 0.35 * ambient_up.rgb, smoothstep(-0.10, 0.06, r.y));
    c = mix(c, 0.55 * ambient_up.rgb, smoothstep(0.05, 0.6, r.y));
    vec2  q = r.xz / max(r.y, 0.05);
    float a = (1.0 - smoothstep(0.45, 0.85, abs(q.y))) * (1.0 - smoothstep(1.6, 3.2, abs(q.x + 0.4))) * smoothstep(0.05, 0.25, r.y);
    float side = smoothstep(0.55, 0.75, abs(r.z)) * smoothstep(0.02, 0.12, r.y) * (1.0 - smoothstep(0.30, 0.50, r.y));
    return c + box.rgb * (a + box.w * side);
}

void main() {
    mediump vec3  n  = normalize(v_normal);
    mediump vec3  v  = normalize(eye.xyz - v_pos);
    mediump float nv = clamp(dot(n, v), 0.0, 1.0);
    mediump float ao = v_color.a;
    mediump vec3  albedo = v_color.rgb;
    mediump vec3  shine  = vec3(0.0);
    mediump float open   = smoothstep(0.15, 0.7, ao);         // reflections vanish in dark corners
    mediump float fresnel = pow(1.0 - nv, 5.0);
    mediump vec3  glow = vec3(0.0);

    if (v_material == 1) {
        albedo *= u_paint.rgb;
        vec3 env = studio(reflect(-v, n));
        // Metal flakes catch the light of a wide area, the clear coat shows a sharp picture.
        shine = env * (0.045 + 0.6 * fresnel) * ambient_up.w + albedo * env * u_paint.w * (0.35 + 0.65 * nv);
        albedo *= 1.0 - 0.45 * u_paint.w;
    } else if (v_material == 2) {
        // Dark glass: a soft sheen where it leans towards the light, the horizon at flat angles.
        vec3  r = reflect(-v, n);
        vec2  q = r.xz / max(r.y, 0.05);
        float sheen = exp(-pow((q.x - 0.30) / 0.62, 2.0)) * (1.0 - smoothstep(0.25, 1.1, abs(q.y))) * smoothstep(0.05, 0.3, r.y);
        shine = (box.rgb * vec3(0.72, 0.94, 1.22) * (0.048 * sheen + 0.004) + mix(sky_low.rgb, ambient_up.rgb, 0.3) * (0.012 + 0.55 * fresnel) * smoothstep(-0.1, 0.1, r.y)) * ambient_up.w;
    } else if (v_material == 3) {
        shine = studio(reflect(-v, n)) * albedo * 0.9;
        albedo *= 0.35;
    } else if (v_material == 4) {
        glow = vec3(0.92, 0.96, 1.0) * (0.25 + 2.2 * u_lamps.z);
    } else if (v_material == 5) {
        glow = vec3(1.0, 0.030, 0.018) * (0.06 + 0.75 * u_lamps.x + 2.6 * u_lamps.y);
        albedo *= 0.5;
    } else if (v_material == 6) {
        albedo *= u_tint.rgb;
        shine = ambient_up.rgb * 0.25 * fresnel;
    }
    mediump vec3 c = albedo * (mix(ambient_down.rgb, ambient_up.rgb, 0.5 + 0.5 * n.y) * ao
                     + light.rgb * max(dot(n, light_dir.xyz), 0.0) * mix(ao, 1.0, 0.5));
    c = c * (1.0 + u_lamps.w) + shine * open + glow;

    float far = 1.0 - exp(-pow(length(v_pos - eye.xyz) / (1.6 * sky_low.w), 1.6));
    c = mix(c, sky_low.rgb, far);
    float a = u_tint.w;
    if (u_mirror < 0.0) a *= exp(-3.2 * v_pos.y) * (0.35 + 0.65 * pow(1.0 - abs(v.y), 3.0));
    frag = vec4(finish(c), a);
}
)";

// ─── Marks on the road: lines, path ────────────────────────────────────────

/// Strips along the road. Attributes: position (2), across -1..1, along [m]; line half width, dash share, brightness, reach.
constexpr const char* kStripVs = R"(
layout(location = 0) in vec4 a_place;
layout(location = 1) in vec4 a_look;
out highp vec4 v_place;
out mediump vec4 v_look;
void main() {
    v_place = vec4(a_place.zw, a_place.xy);
    v_look  = a_look;
    gl_Position = view_proj * vec4(a_place.x, 0.0, a_place.y, 1.0);
}
)";

constexpr const char* kLineFs = R"(
in highp vec4 v_place;      // metres from the line's middle, metres along
in mediump vec4 v_look;     // half width, dash share, opacity, end
uniform vec4 u_color;
out vec4 frag;
const float kDash = 6.0, kPeriod = 15.0;
float dashes(float x, float w) {
    vec2 e = vec2(x + 0.5 * w, x - 0.5 * w) / kPeriod;
    vec2 i = floor(e) * kDash + min(fract(e) * kPeriod, vec2(kDash));
    return clamp((i.x - i.y) / w, 0.0, 1.0);
}
void main() {
    float w  = max(fwidth(v_place.x), 1e-3);
    float hw = max(v_look.x, 0.55 * w);                   // never thinner than about one pixel ...
    float body = clamp((hw - abs(v_place.x)) / w + 0.5, 0.0, 1.0) * min(1.0, 1.6 * v_look.x / hw);   // ... but fainter
    float halo = exp(-abs(v_place.x) / 0.16) * 0.16 * u_color.w;
    float s  = v_place.y + path.y;
    float on = mix(1.0, dashes(s, max(fwidth(s), 1e-3)), v_look.y);
    float near_dash = mix(1.0, dashes(s, max(fwidth(s), 1.6)), v_look.y);        // the halo has no hard ends
    float a  = max(body * on, halo * near_dash) * v_look.z;
    frag = vec4(u_color.rgb * a, a);
}
)";

constexpr const char* kPathFs = R"(
in highp vec4 v_place;      // -1..1 across, metres along
in mediump vec4 v_look;     // -, -, opacity, length
uniform vec4 u_color;       // w = how urgent, 0..1
out vec4 frag;
void main() {
    float x    = abs(v_place.x);
    float w    = max(fwidth(v_place.x), 1e-3);
    float side = 1.0 - smoothstep(1.0 - 1.5 * w, 1.0, x);
    float rim  = smoothstep(0.80 - w, 0.97, x) * side;
    float t    = v_place.y / v_look.w;
    float fade = smoothstep(0.0, 0.12, t) * (1.0 - smoothstep(mix(0.35, 0.9, u_color.w), 1.0, t));
    // Slow waves running ahead of the car.
    float wave = 0.5 + 0.5 * sin(6.2831853 * (v_place.y / 14.0 - path.w * 0.35));
    wave *= wave * (1.0 - smoothstep(1.5, 5.0, fwidth(v_place.y)));
    float a = side * (0.09 + 0.15 * x * x + 0.09 * wave + 0.24 * u_color.w) + 0.40 * rim;
    a *= fade * v_look.z;
    frag = vec4(mix(u_color.rgb, vec3(1.0), 0.12 * wave + 0.15 * rim) * a, a);
}
)";

// ─── Marks that belong to one road user ────────────────────────────────────

/// One rectangle per instance: centre x z, sine and cosine of the heading; half length, half width, kind, layer; colour.
constexpr const char* kDecalVs = R"(
layout(location = 0) in vec4 i_place;
layout(location = 1) in vec4 i_shape;
layout(location = 2) in vec4 i_color;
out highp vec2 v_local;                    // metres: forward, right
out mediump vec2 v_uv;
flat out mediump vec4 v_shape;
flat out mediump vec4 v_color;
void main() {
    vec2 corner = vec2((gl_VertexID & 1) == 0 ? -1.0 : 1.0, (gl_VertexID & 2) == 0 ? -1.0 : 1.0);
    // Bars and crossings get a margin for their soft border.
    v_local = corner * (i_shape.xy + (i_shape.z > 4.5 ? 0.12 : 0.0));
    v_uv    = vec2(0.5 + 0.5 * corner.y, 0.5 + 0.5 * corner.x);
    vec2 p  = i_place.xy + v_local.x * vec2(i_place.w, i_place.z) + v_local.y * vec2(-i_place.z, i_place.w);
    v_shape = i_shape;
    v_color = i_color;
    gl_Position = view_proj * vec4(p.x, 0.0, p.y, 1.0);
}
)";

constexpr const char* kDecalFs = R"(
in highp vec2 v_local;
in mediump vec2 v_uv;
flat in mediump vec4 v_shape;
flat in mediump vec4 v_color;
uniform mediump sampler2DArray u_shadow;
out vec4 frag;             // premultiplied: alpha 0 adds light, alpha 1 covers

float roundedBox(vec2 p, vec2 half_size, float r) {
    vec2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
void main() {
    int kind = int(v_shape.z + 0.5);
    if (kind == 0) {                       // baked shadow of a model
        float a = texture(u_shadow, vec3(v_uv, v_shape.w)).r;
        frag = vec4(v_color.rgb, 1.0) * (a * v_color.a);
    } else if (kind == 1) {                // vague shadow of an uncertain road user
        vec2  q = v_local / v_shape.xy;
        float a = max(1.0 - dot(q, q), 0.0);
        frag = vec4(v_color.rgb, 1.0) * (a * a * v_color.a);
    } else if (kind == 2) {                // light on the road
        vec2  q = v_local / v_shape.xy;
        float a = max(1.0 - dot(q, q), 0.0);
        frag = vec4(v_color.rgb * v_color.a * a * a, 0.0);
    } else if (kind == 3) {                // distance band behind the lead: bright edge, fading towards us
        float t = 0.5 + 0.5 * v_local.x / v_shape.x;           // 1 at the vehicle
        float w = max(fwidth(v_local.x), 1e-3), wy = max(fwidth(v_local.y), 1e-3);
        float ends = 1.0 - smoothstep(v_shape.y - 0.35 - wy, v_shape.y, abs(v_local.y));
        float bar  = clamp((max(0.11, 0.9 * w) - (v_shape.x - 0.12 - v_local.x)) / w + 0.5, 0.0, 1.0);
        float body = 0.55 * pow(t, 2.2);
        float a = max(body, bar) * ends * v_color.a;
        frag = vec4(mix(v_color.rgb, vec3(1.0), 0.25 * bar) * a, a);
    } else if (kind == 5) {                // zebra crossing: bars across the way people walk
        float w = max(fwidth(v_local.x), 1e-3), wy = max(fwidth(v_local.y), 1e-3);
        vec2  e = (vec2(v_local.x + 0.5 * w, v_local.x - 0.5 * w) + v_shape.x - 0.25);
        vec2  i = floor(e) * 0.5 + min(fract(e), vec2(0.5));
        float bars = clamp((i.x - i.y) / w, 0.0, 1.0);
        vec2  end = clamp((v_shape.xy - abs(v_local)) / vec2(w, wy) + 0.5, 0.0, 1.0);
        float a = bars * end.x * end.y * v_color.a;
        frag = vec4(v_color.rgb * a, a);
    } else if (kind == 6) {                // painted bar: never thinner than a pixel, but fainter
        vec2  w = max(fwidth(v_local), vec2(1e-3)), h = max(v_shape.xy, 0.5 * w);
        vec2  c = clamp((h - abs(v_local)) / w + 0.5, 0.0, 1.0) * v_shape.xy / h;
        float a = c.x * c.y * v_color.a;
        frag = vec4(v_color.rgb * a, a);
    } else {                               // ring around a person or a crossing road user
        float d = roundedBox(v_local, v_shape.xy - 0.25, min(v_shape.x, v_shape.y) - 0.25);
        float w = max(fwidth(d), 1e-3);
        float line = 1.0 - smoothstep(0.05, 0.05 + 1.5 * w, abs(d));
        float a = max(line, 0.28 * (1.0 - smoothstep(-0.9, 0.0, d))) * v_color.a;
        frag = vec4(v_color.rgb * a, a);
    }
}
)";

// ─── Glow around lamps ─────────────────────────────────────────────────────

constexpr const char* kGlowVs = R"(
layout(location = 0) in vec4 i_place;      // position, radius
layout(location = 1) in vec4 i_color;      // w = stretch to the side
out mediump vec2 v_local;
flat out mediump vec3 v_color;
void main() {
    v_local = vec2((gl_VertexID & 1) == 0 ? -1.0 : 1.0, (gl_VertexID & 2) == 0 ? -1.0 : 1.0);
    v_color = i_color.rgb;
    vec3 to = eye.xyz - i_place.xyz;
    vec3 p  = i_place.xyz + normalize(to) * min(0.35, 0.2 * length(to))
            + (normalize(ray_x.xyz) * v_local.x * i_color.w + normalize(ray_y.xyz) * v_local.y) * i_place.w;
    gl_Position = view_proj * vec4(p, 1.0);
}
)";

constexpr const char* kGlowFs = R"(#version 300 es
precision mediump float;
in vec2 v_local;
flat in vec3 v_color;
out vec4 frag;
void main() {
    float r2 = min(dot(v_local, v_local), 1.0);
    float a = exp(-5.0 * r2) * (1.0 - r2);
    frag = vec4(v_color * a, 0.0);
}
)";

constexpr const char* kCopyFs = R"(#version 300 es
precision mediump float;
uniform mediump sampler2D u_picture;
out vec4 frag;
void main() { frag = vec4(texelFetch(u_picture, ivec2(gl_FragCoord.xy), 0).rgb, 1.0); }
)";

} // namespace miles::view::glsl

#endif // MILES_VIEW_SHADERS_HPP
