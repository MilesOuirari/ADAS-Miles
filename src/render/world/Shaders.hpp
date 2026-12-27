#ifndef ADAS_RENDER_WORLD_SHADERS_HPP
#define ADAS_RENDER_WORLD_SHADERS_HPP

/**
 * @file Shaders.hpp
 * @brief GLSL sources of the 3D world.
 *
 * All colours are lit in linear space; finish() applies exposure, tone mapping
 * and gamma as the last step, because the window framebuffer is not sRGB.
 */

#include <string>

namespace adas::render::world::glsl {

// ─── Shared by every program ───────────────────────────────────────────────

/// Mirrors FrameUniforms in Frame.hpp.
constexpr const char* kFrameBlock = R"(#version 330 core
layout(std140) uniform Frame {
    mat4 view_proj;
    mat4 inv_view_proj;
    mat4 light_vp;
    vec4 camera;        // scene position, w = time
    vec4 cam_right;
    vec4 cam_up;
    vec4 sun_dir;       // towards the light, w = shadow map texel size in metres
    vec4 sun_color;     // w = night, 0..1
    vec4 amb_sky;       // w = exposure
    vec4 amb_ground;    // w = fog density
    vec4 zenith;        // w = cloud cover
    vec4 horizon;       // w = street lamp strength
    vec4 glow;          // sky colour towards the sun, w = town skyline instead of hills
    vec4 cloud;         // w = headlight strength
    vec4 hill;          // colour of the horizon silhouettes
    vec4 grass_a;       // w = town ground instead of grass
    vec4 grass_b;       // w = farmland patches
    vec4 road;          // s of texel 0 relative to the ego, last texel, ego s wrapped, ego d
    vec4 plane;         // ego position in the plane, wrapped
};
)";

constexpr const char* kBend = R"(
uniform sampler2D u_road;   // x, z, heading of the centreline every 2 m

// (s relative to the ego, height, d) -> scene. axis = (sin, cos) of the road heading.
vec3 bend(vec3 p, out vec2 axis) {
    float f = clamp((p.x - road.x) * 0.5, 0.0, road.y - 0.001);
    int   i = int(f);
    vec3  r = mix(texelFetch(u_road, ivec2(i, 0), 0).xyz, texelFetch(u_road, ivec2(i + 1, 0), 0).xyz, f - float(i));
    axis = vec2(sin(r.z), cos(r.z));
    return vec3(r.x + p.z * axis.y, p.y, r.y + p.z * axis.x);
}
vec3 bendNormal(vec3 n, vec2 axis) {
    return vec3(n.x * axis.x + n.z * axis.y, n.y, -n.x * axis.y + n.z * axis.x);
}
)";

constexpr const char* kLighting = R"(
uniform sampler2DShadow u_shadow;
uniform sampler2D       u_noise;

vec3 skyGradient(vec3 dir) {
    float h   = clamp(dir.y, 0.0, 1.0);
    vec3  c   = mix(horizon.rgb, zenith.rgb, 1.0 - exp(-4.2 * h));
    float sun = max(dot(dir, sun_dir.xyz), 0.0);
    float low = exp(-3.0 * h);
    float amount = 0.30 * pow(sun, 5.0) * low + 0.45 * pow(sun, 48.0);
    // By day the glow brightens the blue; after sunset it replaces it, or orange turns pink.
    return c * (1.0 - min(1.6 * amount, 0.9) * sun_color.w) + glow.rgb * amount;
}

// What distance fades into: the horizon sky with a trace of the hills in front of it.
vec3 haze(vec3 ray) {
    vec3 dir = normalize(vec3(ray.x, 0.0, ray.z));
    return mix(skyGradient(vec3(dir.x, 0.012, dir.z)), hill.rgb, 0.24);
}

vec3 applyFog(vec3 color, vec3 pos) {
    vec3  ray  = pos - camera.xyz;
    float dist = length(ray);
    float f    = 1.0 - exp(-pow(dist * amb_ground.w, 1.35));
    return mix(color, haze(ray), f);
}

float fogTransmission(vec3 pos) {
    return exp(-pow(length(pos - camera.xyz) * amb_ground.w, 1.35));
}

// Keeps hue and saturation up to the shoulder, then rolls off towards white.
vec3 finish(vec3 c) {
    c *= amb_sky.w;
    float peak = max(c.r, max(c.g, c.b));
    const float start = 0.72;
    if (peak > start) {
        float d  = 1.0 - start;
        float np = 1.0 - d * d / (peak + d - start);
        c *= np / peak;
        c  = mix(c, vec3(np), 1.0 - 1.0 / (0.18 * (peak - np) + 1.0));
    }
    return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2));
}

float shadowAt(vec3 pos, vec3 n) {
    float slope = 1.0 - clamp(dot(n, sun_dir.xyz), 0.0, 1.0);
    vec4  p     = light_vp * vec4(pos + n * sun_dir.w * (1.0 + 2.5 * slope), 1.0);
    vec3  q     = p.xyz * 0.5 + 0.5;
    vec2  edge  = abs(p.xy);
    float fade  = smoothstep(0.86, 0.98, max(edge.x, edge.y));
    if (fade >= 1.0 || q.z >= 1.0) return 1.0;
    float t = 1.0 / float(textureSize(u_shadow, 0).x);
    float sum = 0.0;
    // Four bilinear comparisons half a texel off centre cover a smooth 3x3 footprint.
    sum += texture(u_shadow, vec3(q.xy + t * vec2(-0.75, -0.25), q.z));
    sum += texture(u_shadow, vec3(q.xy + t * vec2( 0.25, -0.75), q.z));
    sum += texture(u_shadow, vec3(q.xy + t * vec2( 0.75,  0.25), q.z));
    sum += texture(u_shadow, vec3(q.xy + t * vec2(-0.25,  0.75), q.z));
    return mix(sum * 0.25, 1.0, fade);
}

// Pools of light under the street lamps (every 30 m on both sides) and the ego's low beam.
vec3 nightLight(vec2 sd, vec3 pos) {
    vec3 sum = vec3(0.0);
    if (horizon.w > 0.0) {
        float along = 0.5 + 0.5 * cos((sd.x + road.z) * 6.2831853 / 30.0);
        float side  = exp(-pow((abs(sd.y) - 5.6) / 6.6, 2.0));
        sum += vec3(1.0, 0.74, 0.44) * horizon.w * side * mix(0.30, 1.0, along * along);
    }
    if (cloud.w > 0.0 && sd.x > 1.5) {
        float x     = sd.x - 2.0;
        float width = 1.5 + 0.12 * x;
        float lat   = (sd.y - road.w) / width;
        float beam  = smoothstep(0.0, 9.0, x) * exp(-x / 30.0) * exp(-lat * lat) * (1.0 - smoothstep(0.9, 1.9, pos.y));
        sum += vec3(1.0, 0.93, 0.80) * 1.7 * cloud.w * beam;
    }
    return sum;
}

vec3 lit(vec3 albedo, vec3 n, vec3 pos, vec2 sd, float ao, float shadow) {
    vec3 ambient = mix(amb_ground.rgb, amb_sky.rgb, 0.5 + 0.5 * n.y) * ao;
    vec3 direct  = sun_color.rgb * max(dot(n, sun_dir.xyz), 0.0) * shadow;
    vec3 night   = nightLight(sd, pos) * (0.35 + 0.65 * max(n.y, 0.0)) * ao;
    return albedo * (ambient + direct + night);
}
)";

// ─── Vehicles, people, signs: one matrix per instance ──────────────────────

constexpr const char* kObjectVs = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec2 a_uv;
layout(location = 4) in vec4 a_material;
layout(location = 5) in vec4 i_row0;
layout(location = 6) in vec4 i_row1;
layout(location = 7) in vec4 i_row2;
layout(location = 8) in vec4 i_paint;
layout(location = 9) in vec4 i_cloth;
layout(location = 10) in vec4 i_lamps0;
layout(location = 11) in vec4 i_lamps1;
layout(location = 12) in vec4 i_view;
uniform mat4 u_clip;
out vec3 v_pos;
out vec3 v_normal;
out vec4 v_color;
out vec2 v_uv;
out vec2 v_sd;
flat out vec4 v_material;
flat out float v_lamp;
flat out float v_visible;
void main() {
    vec4 p = vec4(a_pos, 1.0);
    v_pos  = vec3(dot(i_row0, p), dot(i_row1, p), dot(i_row2, p));
    // Rows divided by their squared column lengths: correct normals under non-uniform scale.
    vec3 sq  = i_row0.xyz * i_row0.xyz + i_row1.xyz * i_row1.xyz + i_row2.xyz * i_row2.xyz;
    vec3 n   = a_normal / sq;
    v_normal = vec3(dot(i_row0.xyz, n), dot(i_row1.xyz, n), dot(i_row2.xyz, n));
    v_color  = vec4(pow(a_color.rgb, vec3(2.2)), a_color.a);
    int m = int(a_material.x + 0.5);
    if (m == 1) v_color.rgb *= i_paint.rgb;
    if (m == 8) v_color.rgb *= i_cloth.rgb;
    int slot = int(a_material.y + 0.5);
    v_lamp   = slot < 4 ? i_lamps0[slot] : i_lamps1[slot - 4];
    v_uv       = a_uv;
    v_sd       = vec2(i_paint.w, i_cloth.w);
    v_material = a_material;
    v_visible  = i_view.x;
    gl_Position = i_view.x > 0.0 ? u_clip * vec4(v_pos, 1.0) : vec4(0.0, 0.0, 2.0, 1.0);   // clipped
}
)";

// ─── Scenery baked in road coordinates ─────────────────────────────────────

constexpr const char* kSceneryVs = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec2 a_uv;
layout(location = 4) in vec4 a_material;
uniform mat4  u_clip;
uniform float u_cell_s;    // s of the cell origin relative to the ego
uniform float u_far;       // everything has sunk into the ground here
out vec3 v_pos;
out vec3 v_normal;
out vec4 v_color;
out vec2 v_uv;
out vec2 v_sd;
flat out vec4 v_material;
flat out float v_lamp;
void main() {
    vec3 p = vec3(a_pos.x + u_cell_s, a_pos.yz);
    p.y   *= 1.0 - smoothstep(u_far - 110.0, u_far, p.x);
    vec2 axis;
    v_pos      = bend(p, axis);
    v_normal   = bendNormal(a_normal, axis);
    v_color    = vec4(pow(a_color.rgb, vec3(2.2)), a_color.a);
    v_uv       = a_uv;
    v_sd       = p.xz;
    v_material = a_material;
    v_lamp     = 1.0;
    gl_Position = u_clip * vec4(v_pos, 1.0);
}
)";

constexpr const char* kDepthFs = R"(#version 330 core
void main() {}
)";

/// Prefix for programs whose instances can fade out.
constexpr const char* kDissolve = "#define DISSOLVE\n";

constexpr const char* kSolidFs = R"(
in vec3 v_pos;
in vec3 v_normal;
in vec4 v_color;
in vec2 v_uv;
in vec2 v_sd;
flat in vec4 v_material;
flat in float v_lamp;
#ifdef DISSOLVE
flat in float v_visible;
#endif
uniform sampler2D u_sign;
out vec4 frag;

float hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1130, 0.0973));
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}
float band(float x, float a, float b, float w) {
    return clamp((min(x + 0.5 * w, b) - max(x - 0.5 * w, a)) / w, 0.0, 1.0);
}

vec3 g_emissive = vec3(0.0);
float g_mirror  = 0.0;    // weight of the sky reflection at normal incidence

// Window grid. uv counts window columns and storeys, so the filter width is in cells.
vec3 facade(vec3 wall, vec3 n) {
    vec2  fw   = max(fwidth(v_uv), vec2(1e-4));
    vec2  cell = floor(v_uv);
    vec2  f    = v_uv - cell;
    float seed = v_material.z;
    int   type = int(v_material.y + 0.5);
    //                 residential          office band          shop front           house
    vec4  r = type == 0 ? vec4(0.24, 0.76, 0.26, 0.80) :
              type == 1 ? vec4(0.05, 0.95, 0.30, 0.86) :
              type == 2 ? vec4(0.07, 0.93, 0.10, 0.74) : vec4(0.30, 0.70, 0.30, 0.78);
    float glass = band(f.x, r.x, r.y, fw.x) * band(f.y, r.z, r.w, fw.y);
    float frame = band(f.x, r.x - 0.05, r.y + 0.05, fw.x) * band(f.y, r.z - 0.05, r.w + 0.035, fw.y);
    // Far away a cell is smaller than a pixel: use the average instead of the pattern.
    float far = smoothstep(0.6, 1.6, max(fw.x, fw.y));
    float avg = (r.y - r.x) * (r.w - r.z);
    glass = mix(glass, avg, far);
    frame = mix(frame, avg, far);

    float h       = hash(vec3(cell, seed));
    float share   = type == 2 ? 0.92 : type == 1 ? 0.46 : 0.40;
    float on      = mix(step(h, share), share, far) * smoothstep(0.35, 0.75, sun_color.w);
    float curtain = 0.55 + 0.45 * hash(vec3(cell.yx, seed + 7.0));
    vec3  lamp    = mix(vec3(1.0, 0.62, 0.28), vec3(1.0, 0.82, 0.58), hash(vec3(cell, seed + 3.0)));
    // Brighter towards the ceiling, as a lit room looks from outside.
    if (type == 2) {
        // Displays behind the shop window: uneven silhouettes in the lower part.
        vec2  shelf = vec2(floor(v_uv.x * 6.0), seed);
        float top   = 0.20 + 0.26 * hash(vec3(shelf, 1.0));
        curtain = mix(1.0, 0.42 + 0.35 * hash(vec3(shelf, 2.0)), (1.0 - smoothstep(top - fw.y, top + fw.y, f.y)) * (1.0 - far));
    }
    g_emissive += lamp * on * glass * curtain * (type == 2 ? 1.15 : 1.0) * (0.55 + 0.6 * clamp((f.y - r.z) / (r.w - r.z), 0.0, 1.0));
    g_mirror    = 0.34 * glass * (1.0 - 0.7 * on);
    vec3 pane   = mix(vec3(0.045, 0.060, 0.075), vec3(0.11, 0.13, 0.145), step(0.72, h) * (1.0 - far));
    vec3 trim   = mix(wall * 0.72, vec3(0.78), type == 0 || type == 3 ? 0.55 : 0.0);
    vec3 c      = mix(wall, trim, clamp(frame - glass, 0.0, 1.0));
    // A thin shadow line between storeys keeps large walls from looking blank.
    c *= 1.0 - 0.14 * band(f.y, 0.0, 0.035, fw.y) * (1.0 - far);
    return mix(c, pane, glass);
}

void main() {
#ifdef DISSOLVE
    // Ordered noise instead of blending: no sorting, and the depth buffer stays valid.
    float threshold = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    if (v_visible < 1.0 && v_visible <= threshold) discard;
#endif
    vec3  n      = normalize(v_normal);
    vec3  v      = normalize(camera.xyz - v_pos);
    vec3  albedo = v_color.rgb;
    float gloss  = v_material.w / 255.0;
    int   m      = int(v_material.x + 0.5);

    if (m == 1) {
        g_mirror = 0.035;
        gloss    = 0.75;
    } else if (m == 2) {
        g_mirror = 0.10;
        gloss    = 0.95;
        if (int(v_material.y + 0.5) == 7) g_emissive = vec3(1.0, 0.78, 0.50) * 0.55 * v_lamp;
    } else if (m == 3) {
        int  slot = int(v_material.y + 0.5);
        vec3 c = slot == 0 ? vec3(1.00, 0.93, 0.80) :
                 slot == 1 ? vec3(1.00, 0.035, 0.02) :
                 slot == 2 || slot == 3 ? vec3(1.00, 0.36, 0.01) :
                 slot == 4 ? vec3(1.00, 0.04, 0.02) :
                 slot == 5 ? vec3(1.00, 0.48, 0.02) :
                 slot == 6 ? vec3(0.05, 1.00, 0.38) : vec3(1.00, 0.80, 0.55);
        g_emissive = c * v_lamp * 2.4;
        albedo    *= 1.0 - 0.8 * min(v_lamp, 1.0);
    } else if (m == 4) {
        albedo = facade(albedo, n);
        gloss  = 0.0;
    } else if (m == 5) {
        // Slabs of 0.6 x 0.4 m with every second row shifted by half a slab.
        vec2  p   = vec2(v_sd.x + road.z, v_sd.y) / vec2(0.8, 0.5);
        float row = floor(p.y);
        p.x += 0.5 * mod(row, 2.0);
        vec2  fw    = max(fwidth(vec2(v_sd.x / 0.8, v_sd.y / 0.5)), vec2(1e-4));
        vec2  f     = abs(fract(p) - 0.5);
        float joint = max(smoothstep(0.5 - 0.02 - fw.x, 0.5, f.x), smoothstep(0.5 - 0.03 - fw.y, 0.5, f.y));
        float fade  = clamp(1.0 - 1.4 * max(fw.x, fw.y), 0.0, 1.0);
        float tone  = hash(vec3(mod(floor(p.x), 4500.0), row, 3.0)) - 0.5;
        float dirt  = texture(u_noise, vec2(v_sd.x + road.z, v_sd.y) / 24.0).r - 0.5;
        albedo *= 1.0 + fade * (0.14 * tone - 0.20 * joint) + 0.22 * dirt;
    } else if (m == 6) {
        g_emissive = vec3(1.0, 0.80, 0.52) * 3.0 * horizon.w;
    } else if (m == 7) {
        // The digits of the sign textures live in the red channel (ring and field are both
        // pure red there), so they can be squeezed to fit: three digits overlap the ring.
        vec2  p  = v_uv * 2.0 - 1.0;
        float d  = length(p);
        float w  = max(fwidth(d), 1e-4);
        float squeeze = v_lamp > 0.5 ? 0.70 : 0.95;                // lamp slot 0 = three digits
        vec2  q  = vec2(p.x / squeeze, p.y) * 0.5 + 0.5;
        float digit = abs(q.x - 0.5) < 0.42 && abs(p.y) < 0.38 ? 1.0 - texture(u_sign, vec2(q.x, 1.0 - q.y)).r : 0.0;
        float ring = smoothstep(0.76 - w, 0.76 + w, d);
        albedo = mix(vec3(0.80), vec3(0.015), digit);
        albedo = mix(albedo, vec3(0.62, 0.012, 0.015), ring);
        albedo = mix(albedo, vec3(0.75), smoothstep(0.965 - w, 0.965 + w, d));
        // Retro-reflective sheeting: signs stay legible in the dark.
        g_emissive = albedo * 0.45 * sun_color.w;
        gloss = 0.2;
    }

    float shadow = shadowAt(v_pos, n);
    vec3  c      = lit(albedo, n, v_pos, v_sd, v_color.a, shadow);

    float nv = max(dot(n, v), 0.0);
    if (gloss > 0.0) {
        vec3  h = normalize(v + sun_dir.xyz);
        float e = exp2(3.0 + 7.0 * gloss);
        c += sun_color.rgb * shadow * gloss * gloss * 0.5 * pow(max(dot(n, h), 0.0), e) * step(0.0, dot(n, sun_dir.xyz));
    }
    if (g_mirror > 0.0) {
        vec3  r = reflect(-v, n);
        // Below the horizon a reflection shows the ground, not the sky.
        vec3  env = mix(amb_ground.rgb * 0.35, skyGradient(vec3(r.x, max(r.y, 0.0), r.z)), smoothstep(-0.12, 0.10, r.y));
        float f   = g_mirror + (1.0 - g_mirror) * 0.55 * pow(1.0 - nv, 5.0);
        c = mix(c, env, clamp(f, 0.0, 1.0) * v_color.a);
    }
    c += g_emissive;
    frag = vec4(finish(applyFog(c, v_pos)), 1.0);
}
)";

// ─── Ground: terrain, asphalt and every marking, analytic in (s, d) ────────

constexpr const char* kGroundVs = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
uniform float u_cell_s;
uniform float u_far;
out vec3 v_pos;
out vec3 v_normal;
out vec2 v_sd;
void main() {
    vec3 p = vec3(a_pos.x + u_cell_s, a_pos.yz);
    p.y   *= 1.0 - smoothstep(u_far - 110.0, u_far, p.x);
    vec2 axis;
    v_pos    = bend(p, axis);
    v_normal = bendNormal(a_normal, axis);
    v_sd     = p.xz;
    gl_Position = view_proj * vec4(v_pos, 1.0);
}
)";

constexpr const char* kGroundFs = R"(
in vec3 v_pos;
in vec3 v_normal;
in vec2 v_sd;
out vec4 frag;

uniform int  u_junctions;
uniform int  u_crossings;
uniform int  u_ramps;
uniform vec2 u_junction[8];   // stop line, relative to the ego
uniform vec2 u_crossing[8];   // centre
uniform vec2 u_ramp[4];       // start, end
uniform vec4 u_dash;          // dash, period, line width, 1 = kerbs instead of verges

const float kRampRadius = 232.6;
const float kRampReach  = 200.0;   // as in RoadMath.hpp
const float kRampTaper  = 45.0;

float hash(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}
// Exact box filter of the indicator function of [a, b]: thin lines fade instead of flickering.
float band(float x, float a, float b, float w) {
    return clamp((min(x + 0.5 * w, b) - max(x - 0.5 * w, a)) / w, 0.0, 1.0);
}
float dashes(float x, float on, float period, float w) {
    vec2 e = vec2(x + 0.5 * w, x - 0.5 * w) / period;
    vec2 i = floor(e) * on + min(fract(e) * period, vec2(on));
    return clamp((i.x - i.y) / w, 0.0, 1.0);
}
float line(float x, float centre, float width, float w) {
    return band(x, centre - 0.5 * width, centre + 0.5 * width, w);
}
// Straight-ahead arrow, 5 m long, pointing along +s.
float arrow(float s, float d, float fs, float fd) {
    float shaft = band(s, -2.5, 0.7, fs) * band(d, -0.09, 0.09, fd);
    float half_w = 0.42 * (2.5 - s) / 1.8;
    float head  = band(s, 0.7, 2.5, fs) * band(d, -half_w, half_w, fd);
    return max(shaft, head);
}

void main() {
    float sr = v_sd.x;
    float d  = v_sd.y;
    float s  = sr + road.z;
    float fs = max(fwidth(sr), 1e-4);
    float fd = max(fwidth(d), 1e-4);
    vec3  n  = normalize(v_normal);
    vec2  p  = v_pos.xz + plane.xy;
    bool  town = u_dash.w > 0.5;

    // ─── Open ground ───────────────────────────────────────────────────
    float n0 = texture(u_noise, p / 240.0).r;
    float n1 = texture(u_noise, p / 40.0 + 0.37).r;
    float n2 = texture(u_noise, p / 7.5).g;
    vec3  albedo = mix(grass_a.rgb, grass_b.rgb, smoothstep(0.25, 0.75, 0.6 * n0 + 0.4 * n1));
    albedo *= 0.78 + 0.28 * n1 + 0.18 * n2;
    if (grass_b.w > 0.0) {
        // Farmland: strips behind the first trees, each with its own crop.
        float side = d < 0.0 ? 1.0 : 2.0;
        float a    = abs(d) - 46.0 - 8.0 * sin(s * 0.01570796 + side);
        float row  = floor(a / 78.0);
        float len  = 150.0;
        float col  = mod(floor(s / len + 0.37 * row), 24.0);
        float pick = hash(vec2(col + 91.0 * side, row + 13.0));
        vec3  crop = pick < 0.30 ? vec3(0.300, 0.235, 0.085) :
                     pick < 0.52 ? vec3(0.150, 0.200, 0.045) :
                     pick < 0.72 ? vec3(0.180, 0.120, 0.070) : albedo;
        float fa   = max(fwidth(a), 1e-4);
        float rows = mix(dashes(a, 0.9, 1.8, fa), 0.5, clamp(fa, 0.0, 1.0)) - 0.5;
        crop *= (0.86 + 0.28 * n1) * (1.0 + 0.16 * rows);
        float edge = band(a - row * 78.0, 1.5, 76.5, fa);
        albedo = mix(albedo, crop, grass_b.w * step(0.0, a) * edge);
    }

    // Between the houses of a city the ground is paved.
    albedo = mix(albedo, vec3(0.235, 0.225, 0.205) * (0.75 + 0.35 * n1 + 0.15 * n2), grass_a.w);

    // ─── Which surface is here? ────────────────────────────────────────
    float half_width = town ? 7.32 : 7.95;
    float asphalt = band(d, -half_width, half_width, fd);
    float gravel  = town ? 0.0 : band(d, -8.9, 8.9, fd);

    float paint     = 0.0;
    float open_edge = 0.0;    // right edge line replaced by the merge dashes
    for (int i = 0; i < u_ramps; ++i) {
        float a = u_ramp[i].x, b = u_ramp[i].y;
        if (sr >= a) {
            float t    = clamp((sr - b) / kRampTaper, 0.0, 1.0);
            float edge = mix(10.5, 7.0, t * t * (3.0 - 2.0 * t));
            float w    = max(fwidth(d - edge), 1e-4);
            asphalt = max(asphalt, band(d, 6.0, edge + 0.95, w));
            gravel  = max(gravel, band(d, 6.0, edge + 1.9, w));
            float inside = step(sr, b + kRampTaper);
            paint = max(paint, line(d, edge - 0.15, 0.2, w) * inside);
            paint = max(paint, line(d, 7.0, 0.30, fd) * dashes(s, 3.0, 6.0, fs) * inside);
            open_edge = max(open_edge, inside);
        } else if (a - sr < kRampReach) {
            float x     = a - sr;
            float c     = 8.75 + x * x / (2.0 * kRampRadius);
            float slope = x / kRampRadius;
            float k     = 1.0 / sqrt(1.0 + slope * slope);
            float q     = (d - c) * k;                       // distance across the ramp
            float w     = max(fwidth(q), 1e-4);
            float known = 1.0 - smoothstep(0.75 * kRampReach, kRampReach, x);   // nothing is published beyond
            asphalt = max(asphalt, band(q, -2.05, 2.7, w) * known);
            gravel  = max(gravel, band(q, -3.0, 3.6, w) * known);
            paint   = max(paint, max(line(q, -1.65, 0.2, w), line(q, 1.65, 0.2, w)) * known);
            // Painted island between carriageway and ramp until there is room for grass.
            float left = c - 1.75 / k;
            float gap  = left - 7.0;
            if (gap < 2.6) {
                asphalt = max(asphalt, band(d, 6.0, left, fd));
                float hatch = dashes(s + 1.4 * d, 0.6, 2.6, max(fwidth(sr + 1.4 * d), 1e-4));
                paint = max(paint, band(d, 7.15, left - 0.15, fd) * hatch * smoothstep(0.35, 0.7, gap));
            }
        }
    }

    // ─── Junctions: a crossing road and no markings in the middle ──────
    float dividers = 1.0;
    float solid    = 0.0;
    float edges    = 1.0;
    float gutter   = 1.0;
    for (int i = 0; i < u_junctions; ++i) {
        float x = sr - u_junction[i].x;
        if (x < -60.0 || x > 60.0) continue;
        float cross_road = band(x, 6.0, 20.0, fs);
        float outside    = 1.0 - band(d, -7.32, 7.32, fd);
        asphalt  = max(asphalt, cross_road);
        dividers *= 1.0 - band(x, 0.0, 21.5, fs);
        edges    *= 1.0 - band(x, 0.4, 24.0, fs);
        gutter   *= 1.0 - band(x, 1.5, 24.5, fs);
        solid    = max(solid, band(x, -18.0, 0.0, fs));
        paint    = max(paint, band(x, 0.0, 0.5, fs) * band(d, -6.75, 6.75, fd));
        for (int l = 0; l < 4; ++l) {
            paint = max(paint, arrow(x + 9.0, d - (-5.25 + 3.5 * float(l)), fs, fd));
        }
        float u    = x - 13.0;                               // across the crossing road
        float away = abs(d);
        float far  = step(11.5, away);
        paint = max(paint, far * line(u, 0.0, 0.14, fs) * max(step(away, 28.0), dashes(d, 3.0, 9.0, fd)));
        paint = max(paint, far * max(line(u, -3.5, 0.12, fs), line(u, 3.5, 0.12, fs)) * dashes(d, 3.0, 9.0, fd));
        paint = max(paint, far * outside * max(line(u, -6.8, 0.12, fs), line(u, 6.8, 0.12, fs)));
        // Stop lines of the crossing traffic; it keeps right as well.
        paint = max(paint, band(-d, 11.2, 11.7, fd) * band(u, -6.7, -0.2, fs));
        paint = max(paint, band( d, 11.2, 11.7, fd) * band(u, 0.2, 6.7, fs));
    }
    for (int i = 0; i < u_crossings; ++i) {
        float x = sr - u_crossing[i].x;
        if (abs(x) > 60.0) continue;
        dividers *= 1.0 - band(x, -5.0, 2.6, fs);
        edges    *= 1.0 - band(x, -2.6, 2.6, fs);
        solid     = max(solid, band(x, -20.0, -5.0, fs));
        paint     = max(paint, band(x, -2.0, 2.0, fs) * dashes(d + 7.0, 0.5, 1.0, fd) * band(d, -7.0, 7.0, fd));
        paint     = max(paint, band(x, -5.0, -4.6, fs) * band(d, -6.75, 6.75, fd));
    }

    // ─── Lane markings ─────────────────────────────────────────────────
    float dash  = max(dashes(s, u_dash.x, u_dash.y, fs), solid);
    float lanes = line(d, -3.5, u_dash.z, fd) + line(d, 0.0, u_dash.z, fd) + line(d, 3.5, u_dash.z, fd);
    paint = max(paint, lanes * dash * dividers);
    paint = max(paint, line(d, -6.8, u_dash.z * 1.25, fd) * edges);
    paint = max(paint, line(d, 6.8, u_dash.z * 1.25, fd) * edges * (1.0 - open_edge));

    // ─── Asphalt ───────────────────────────────────────────────────────
    vec2  q     = vec2(s, d);
    float grain = texture(u_noise, q / 2.5).b;
    float mid   = texture(u_noise, q / vec2(30.0, 10.0)).g;
    float broad = texture(u_noise, q / vec2(120.0, 24.0)).r;
    float tar   = 0.098 * (0.80 + 0.24 * broad + 0.16 * mid) * (0.72 + 0.56 * grain);
    float lane  = (fract((d + 7.0) / 3.5) - 0.5) * 3.5;
    float track = exp(-pow((abs(lane) - 0.82) / 0.30, 2.0));
    float on_main = band(d, -7.0, 7.0, fd);
    tar *= 1.0 + on_main * (0.09 * track - 0.07 * exp(-lane * lane * 5.0));
    // Occasional resurfaced rectangles, one lane wide.
    vec2  slab = vec2(floor(s / 36.0), floor((d + 7.0) / 3.5));
    float pick = hash(vec2(mod(slab.x, 100.0), slab.y) + 3.0);
    if (pick > 0.90 && on_main > 0.0) {
        float x0   = 4.0 + 90.0 * (pick - 0.90);
        float x    = s - slab.x * 36.0;
        float len  = 6.0 + 14.0 * fract(pick * 97.0);
        float body = band(x, x0, x0 + len, fs) * band(lane, -1.55, 1.55, fd);
        float core = band(x, x0 + 0.08, x0 + len - 0.08, fs) * band(lane, -1.47, 1.47, fd);
        tar *= 1.0 - (0.16 * core + 0.40 * (body - core)) * dividers;
    }
    vec3 road_color = tar * vec3(0.98, 1.0, 1.05);
    if (town) {
        float g = (band(abs(d), 7.0, 7.32, fd)) * gutter;
        road_color = mix(road_color, vec3(0.20, 0.195, 0.185) * (0.8 + 0.4 * grain), g);
    }
    float wear = 0.80 + 0.20 * smoothstep(0.25, 0.55, 0.5 * mid + 0.5 * grain);
    road_color = mix(road_color, vec3(0.66, 0.66, 0.64), clamp(paint, 0.0, 1.0) * wear);

    vec3 verge = vec3(0.225, 0.200, 0.165) * (0.62 + 0.45 * n2 + 0.35 * grain);
    albedo = mix(albedo, verge, gravel);
    albedo = mix(albedo, road_color, asphalt);

    float shadow = shadowAt(v_pos, n);
    vec3  c      = lit(albedo, n, v_pos, v_sd, 1.0, shadow);
    // Worn asphalt shines a little when looking towards a low sun.
    vec3  h  = normalize(normalize(camera.xyz - v_pos) + sun_dir.xyz);
    c += sun_color.rgb * shadow * asphalt * (1.0 - 0.6 * clamp(paint, 0.0, 1.0)) * 0.05 * pow(max(dot(n, h), 0.0), 26.0);
    frag = vec4(finish(applyFog(c, v_pos)), 1.0);
}
)";

// ─── Sky ───────────────────────────────────────────────────────────────────

constexpr const char* kSkyVs = R"(
out vec3 v_dir;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    vec4 far = inv_view_proj * vec4(p, 1.0, 1.0);
    v_dir = far.xyz / far.w - camera.xyz;
    gl_Position = vec4(p, 1.0, 1.0);
}
)";

constexpr const char* kSkyFs = R"(
in vec3 v_dir;
out vec4 frag;

float ridge(float turn, float repeat, float row) {
    // An integer number of repeats closes the ring; explicit LOD hides the atan seam.
    float a = textureLod(u_noise, vec2(turn * repeat, row), 0.0).r;
    float b = textureLod(u_noise, vec2(turn * repeat * 4.0, row + 0.31), 0.0).g;
    return 0.72 * a + 0.28 * b;
}
float blocks(float turn, float count, float row) {
    float i = floor(turn * count);
    float a = textureLod(u_noise, vec2((i + 0.5) / 256.0, row), 0.0).b;
    float b = textureLod(u_noise, vec2(turn * 5.0, row + 0.2), 0.0).r;
    return a * a * smoothstep(0.35, 0.70, b);
}

void main() {
    vec3 dir = normalize(v_dir);
    vec3 c   = skyGradient(dir);

    if (dir.y > 0.0) {
        float sun  = max(dot(dir, sun_dir.xyz), 0.0);
        c += sun_color.rgb * (1.0 - zenith.w * 0.8) * (1.0 - smoothstep(0.2, 0.5, sun_color.w)) * smoothstep(0.99955, 0.99985, sun) * 3.0;

        // Flat cloud layer; the offset in the divisor keeps it finite at the horizon.
        vec2  uv   = dir.xz / (dir.y + 0.16) * 0.075 + camera.w * vec2(0.00025, 0.0001);
        float n    = 0.58 * texture(u_noise, uv).r + 0.27 * texture(u_noise, uv * 2.7 + 0.4).g + 0.15 * texture(u_noise, uv * 7.1).r;
        float cov  = smoothstep(1.0 - zenith.w, 1.0 - zenith.w + 0.30, n + 0.18);
        float thin = smoothstep(0.015, 0.22, dir.y);
        vec3  lit_cloud = cloud.rgb + glow.rgb * 0.6 * pow(sun, 6.0);
        c = mix(c, mix(lit_cloud, cloud.rgb * 0.82, smoothstep(0.55, 1.0, n + 0.18 * zenith.w)), cov * thin * 0.85);
    }

    float turn = atan(dir.x, -dir.z) / 6.2831853;
    float w    = max(fwidth(dir.y), 1e-5);
    vec3  base = haze(dir);
    float far_h  = 0.010 + 0.075 * pow(ridge(turn, 3.0, 0.13), 1.6);
    float near_h = 0.004 + 0.030 * ridge(turn, 11.0, 0.57);
    if (glow.w > 0.5) {
        far_h  = 0.012 + 0.110 * blocks(turn, 210.0, 0.21);
        near_h = 0.010 + 0.060 * blocks(turn, 330.0, 0.67);
    }
    c = mix(c, mix(base, hill.rgb, 0.10), 1.0 - smoothstep(-w, w, dir.y - far_h));
    c = mix(c, mix(base, hill.rgb, 0.32), 1.0 - smoothstep(-w, w, dir.y - near_h));
    c = mix(c, base, 1.0 - smoothstep(0.0, 0.004, dir.y));
    frag = vec4(finish(c), 1.0);
}
)";

// ─── Plain ground beyond the detailed terrain ──────────────────────────────

constexpr const char* kPlainVs = R"(
out vec3 v_pos;
void main() {
    vec2 corner = vec2((gl_VertexID & 1) == 0 ? -1.0 : 1.0, (gl_VertexID & 2) == 0 ? -1.0 : 1.0);
    v_pos = vec3(camera.x + corner.x * 2400.0, -1.6, camera.z + corner.y * 2400.0);
    gl_Position = view_proj * vec4(v_pos, 1.0);
}
)";

constexpr const char* kPlainFs = R"(
in vec3 v_pos;
out vec4 frag;
void main() {
    vec2  p = v_pos.xz + plane.xy;
    float n = texture(u_noise, p / 240.0).r;
    vec3  albedo = mix(mix(grass_a.rgb, grass_b.rgb, n), vec3(0.22, 0.21, 0.19), grass_a.w);
    frag = vec4(finish(applyFog(lit(albedo, vec3(0.0, 1.0, 0.0), v_pos, vec2(-100.0, 400.0), 1.0, 1.0), v_pos)), 1.0);
}
)";

// ─── Decals: contact shadows, light on the road, lead bracket ──────────────

constexpr const char* kDecalVs = R"(
layout(location = 0) in vec4 i_place;    // scene x, z, sin, cos of the heading
layout(location = 1) in vec4 i_shape;    // half length, half width, kind, height
layout(location = 2) in vec4 i_color;
out vec2 v_local;                        // metres from the centre: forward, right
out vec3 v_pos;
flat out vec3 v_shape;
flat out vec4 v_color;
void main() {
    vec2 corner = vec2((gl_VertexID & 1) == 0 ? -1.0 : 1.0, (gl_VertexID & 2) == 0 ? -1.0 : 1.0);
    v_local = corner * i_shape.xy;
    vec2 xz = i_place.xy + v_local.x * vec2(i_place.z, -i_place.w) + v_local.y * vec2(i_place.w, i_place.z);
    v_pos   = vec3(xz.x, i_shape.w, xz.y);
    v_shape = i_shape.xyz;
    v_color = i_color;
    gl_Position = view_proj * vec4(v_pos, 1.0);
}
)";

constexpr const char* kDecalFs = R"(
in vec2 v_local;
in vec3 v_pos;
flat in vec3 v_shape;
flat in vec4 v_color;
out vec4 frag;    // premultiplied: alpha 0 adds light, alpha > 0 covers

float roundedBox(vec2 p, vec2 half_size, float r) {
    vec2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    int kind = int(v_shape.z + 0.5);
    if (kind == 0) {
        const float soft = 0.55;                              // blur reaching beyond the body
        float d = roundedBox(v_local, v_shape.xy - soft, 0.35);
        float a = v_color.a * (1.0 - smoothstep(-0.45, soft, d));
        frag = vec4(0.0, 0.0, 0.0, a * fogTransmission(v_pos));
    } else if (kind == 1) {
        float x = (v_local.x + v_shape.x) / (2.0 * v_shape.x);   // 0 at the lamps
        float y = v_local.y / (v_shape.y * (0.35 + 0.65 * x));
        float a = smoothstep(0.0, 0.18, x) * pow(1.0 - x, 1.6) * exp(-3.2 * y * y);
        frag = vec4(v_color.rgb * a * fogTransmission(v_pos), 0.0);
    } else if (kind == 2) {
        vec2  q = v_local / v_shape.xy;
        float a = pow(max(1.0 - dot(q, q), 0.0), 2.0);
        frag = vec4(v_color.rgb * a * fogTransmission(v_pos), 0.0);
    } else {
        // Bracket hugging the rear bumper: a U that is open towards the vehicle's front.
        vec2  size = v_shape.xy - 0.45;
        float d    = roundedBox(v_local, size, 0.42);
        float w    = max(fwidth(d), 1e-3);
        float half_line = max(0.055, 0.6 * w);
        float line = 1.0 - smoothstep(half_line, half_line + 1.2 * w + 0.015, abs(d));
        float halo = exp(-pow(max(abs(d) - half_line, 0.0) / 0.16, 1.2)) * 0.35;
        float open = 1.0 - smoothstep(-0.25 * size.x, 0.75 * size.x, v_local.x);
        float a    = v_color.a * open * max(line, halo);
        frag = vec4(v_color.rgb * a, a);
    }
}
)";

// ─── Planned path ──────────────────────────────────────────────────────────

constexpr const char* kPathVs = R"(
layout(location = 0) in vec4 a_point;    // s relative to the ego, d, across -1..1, metres from the start
uniform float u_height;
out vec2 v_path;
out vec3 v_pos;
void main() {
    vec2 axis;
    v_pos  = bend(vec3(a_point.x, u_height, a_point.y), axis);
    v_path = a_point.zw;
    gl_Position = view_proj * vec4(v_pos, 1.0);
}
)";

constexpr const char* kPathFs = R"(
in vec2 v_path;
in vec3 v_pos;
uniform vec3  u_color;     // sRGB: the assistance layer is drawn over the graded image
uniform float u_length;
uniform float u_flow;      // metres the pattern has travelled
uniform float u_alpha;
uniform float u_fill;      // opacity between the edges
out vec4 frag;

void main() {
    float x    = v_path.x;
    float w    = max(fwidth(x), 1e-3);
    float side = 1.0 - smoothstep(1.0 - 0.10 - 1.5 * w, 1.0, abs(x));
    float rim  = smoothstep(0.66, 0.90, abs(x)) * side;
    float fade_in  = smoothstep(0.0, min(1.6, 0.3 * u_length), v_path.y);
    float fade_out = 1.0 - smoothstep(0.45, 1.0, v_path.y / u_length);
    // Soft waves drifting ahead; the period is in metres, so they stretch with perspective.
    float phase = fract((v_path.y - u_flow) / 11.0 + 0.10 * abs(x));
    float wave  = smoothstep(0.0, 0.75, phase) * (1.0 - smoothstep(0.75, 1.0, phase));
    wave *= 1.0 - smoothstep(1.2, 4.0, fwidth(v_path.y));
    float a = side * (u_fill + 0.20 * wave) + 0.42 * rim;
    vec3  c = mix(u_color, vec3(1.0), 0.10 * wave + 0.16 * rim);
    // Seen from the bonnet the first metres would fill half the image: they recede.
    a *= mix(0.38, 1.0, smoothstep(3.0, 13.0, distance(v_pos, camera.xyz)));
    a *= fade_in * fade_out * u_alpha;
    frag = vec4(c * a, a);
}
)";

// ─── Glow sprites around light sources ─────────────────────────────────────

constexpr const char* kGlowVs = R"(
layout(location = 0) in vec4 i_place;    // scene position, radius
layout(location = 1) in vec4 i_color;
out vec2 v_local;
flat out vec4 v_color;
void main() {
    v_local = vec2((gl_VertexID & 1) == 0 ? -1.0 : 1.0, (gl_VertexID & 2) == 0 ? -1.0 : 1.0);
    vec3 to = camera.xyz - i_place.xyz;
    // Moved towards the viewer so that the lamp housing does not cut the sprite in half.
    vec3 p  = i_place.xyz + normalize(to) * min(0.45, 0.2 * length(to))
            + (cam_right.xyz * v_local.x + cam_up.xyz * v_local.y) * i_place.w;
    v_color = vec4(i_color.rgb * i_color.a * fogTransmission(i_place.xyz), 1.0);
    gl_Position = view_proj * vec4(p, 1.0);
}
)";

constexpr const char* kGlowFs = R"(
in vec2 v_local;
flat in vec4 v_color;
out vec4 frag;
void main() {
    float r2 = dot(v_local, v_local);
    if (r2 >= 1.0) discard;
    float a = exp(-5.5 * r2) * (1.0 - r2) + 0.55 * exp(-60.0 * r2);
    frag = vec4(v_color.rgb * a, 0.0);
}
)";

inline std::string join(std::initializer_list<const char*> parts) {
    std::string s;
    for (const char* p : parts) s += p;
    return s;
}

} // namespace adas::render::world::glsl

#endif // ADAS_RENDER_WORLD_SHADERS_HPP
