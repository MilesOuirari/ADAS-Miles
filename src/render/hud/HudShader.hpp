#ifndef ADAS_RENDER_HUD_HUD_SHADER_HPP
#define ADAS_RENDER_HUD_HUD_SHADER_HPP

namespace adas::render::hud {

constexpr const char* kHudVertexShader = R"glsl(#version 330 core
layout(location = 0) in vec4  i_rect;
layout(location = 1) in vec4  i_a;
layout(location = 2) in vec4  i_b;
layout(location = 3) in vec4  i_color;
layout(location = 4) in vec4  i_color2;
layout(location = 5) in float i_kind;

uniform vec2 u_viewport;

out vec2 v_pos;              // pixels, y down
out vec2 v_uv;
flat out vec4 v_a;
flat out vec4 v_b;
flat out vec4 v_color;
flat out vec4 v_color2;
flat out int  v_kind;

void main() {
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    v_pos    = mix(i_rect.xy, i_rect.zw, corner);
    v_uv     = mix(i_a.xy, i_a.zw, corner);
    v_a      = i_a;
    v_b      = i_b;
    v_color  = i_color;
    v_color2 = i_color2;
    v_kind   = int(i_kind + 0.5);
    gl_Position = vec4(v_pos.x / u_viewport.x * 2.0 - 1.0, 1.0 - v_pos.y / u_viewport.y * 2.0, 0.0, 1.0);
}
)glsl";

constexpr const char* kHudFragmentShader = R"glsl(#version 330 core
in vec2 v_pos;
in vec2 v_uv;
flat in vec4 v_a;
flat in vec4 v_b;
flat in vec4 v_color;
flat in vec4 v_color2;
flat in int  v_kind;

uniform vec2      u_viewport;
uniform sampler2D u_atlas;

out vec4 o_color;            // premultiplied

// ─── Distance functions ─────────────────────────────────────────────────

float box(vec2 p, vec2 half_size, float r) {
    vec2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float segment(vec2 p, vec2 a, vec2 b) {
    vec2 pa = p - a, ba = b - a;
    return length(pa - ba * clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0));
}

// Isosceles trapezoid, half widths `top` and `bottom`, half height `h`.
float trapezoid(vec2 p, float top, float bottom, float h) {
    vec2 k1 = vec2(bottom, h), k2 = vec2(bottom - top, 2.0 * h);
    p.x = abs(p.x);
    vec2 ca = vec2(p.x - min(p.x, p.y < 0.0 ? top : bottom), abs(p.y) - h);
    vec2 cb = p - k1 + k2 * clamp(dot(k1 - p, k2) / dot(k2, k2), 0.0, 1.0);
    float s = (cb.x < 0.0 && ca.y < 0.0) ? -1.0 : 1.0;
    return s * sqrt(min(dot(ca, ca), dot(cb, cb)));
}

// Equilateral triangle pointing up, half side `r`, centred on its centroid.
float triangle(vec2 p, float r) {
    const float k = 1.7320508;
    p = vec2(abs(p.x) - r, -p.y + r / k);
    if (p.x + k * p.y > 0.0) p = vec2(p.x - k * p.y, -k * p.x - p.y) * 0.5;
    p.x -= clamp(p.x, -2.0 * r, 0.0);
    return -length(p) * sign(p.y);
}

// ─── Icons, on a 24 × 24 grid centred on the origin ─────────────────────

float wheel(vec2 p) {
    float d = abs(length(p) - 9.4) - 1.1;
    d = min(d, segment(p, vec2(-9.0, -0.6), vec2(9.0, -0.6)) - 1.1);
    d = min(d, segment(p, vec2(0.0, 0.0), vec2(0.0, 9.0)) - 1.1);
    return min(d, box(p - vec2(0.0, 0.4), vec2(3.0, 2.6), 1.6));
}

// Solid arrow to the right, like the indicator telltale.
float arrow(vec2 p) {
    float head = triangle(vec2(p.y, 2.2 - p.x), 7.2) - 1.3;
    float tail = box(p - vec2(-5.8, 0.0), vec2(5.4, 3.2), 1.0);
    return min(head, tail);
}

float icon(int id, vec2 p) {
    if (id == 0) return wheel(p);
    if (id == 1) {
        float slash = segment(p, vec2(-8.6, -8.6), vec2(8.6, 8.6));
        return min(max(wheel(p), 2.6 - slash), slash - 1.1);
    }
    if (id == 2) {                                  // gauge
        p.y -= 1.6;
        vec2 q  = vec2(abs(p.x), -p.y);
        vec2 sc = vec2(0.7660, -0.6428);            // open over the lower 80°
        float arc = (sc.y * q.x > sc.x * q.y ? length(q - sc * 9.4) : abs(length(q) - 9.4)) - 1.1;
        float needle = segment(p, vec2(0.0), vec2(4.4, -4.4)) - 1.15;
        return min(arc, min(needle, length(p) - 2.3));
    }
    if (id == 3) {                                  // vehicle from behind, gap marker below
        vec2 q = vec2(p.x, p.y + 2.4);
        float body   = box(q - vec2(0.0, 1.6), vec2(8.6, 3.5), 1.7);
        float lights = box(vec2(abs(q.x) - 5.7, q.y - 0.9), vec2(1.4, 0.9), 0.6);
        float cabin  = trapezoid(q - vec2(0.0, -4.4), 4.4, 6.4, 2.4) - 1.0;
        float glass  = trapezoid(q - vec2(0.0, -4.2), 3.9, 5.2, 1.4) - 0.4;
        float wheels = box(vec2(abs(q.x) - 6.0, q.y - 5.8), vec2(1.6, 2.0), 0.7);
        float d = min(max(body, -lights), min(max(cabin, -glass), wheels));
        return min(d, segment(p, vec2(-5.4, 10.4), vec2(5.4, 10.4)) - 1.1);
    }
    if (id == 4) {                                  // stop sign
        vec2 q = abs(p);
        float octagon = max(max(q.x, q.y), (q.x + q.y) * 0.70711) - 9.6;
        return min(abs(octagon) - 1.1, segment(p, vec2(-4.2, 0.0), vec2(4.2, 0.0)) - 1.3);
    }
    if (id == 5) return arrow(p);
    if (id == 6) return arrow(vec2(-p.x, p.y));
    if (id == 7) {
        float d    = triangle(p - vec2(0.0, 3.0), 8.6) - 1.9;
        float mark = min(segment(p, vec2(0.0, -3.6), vec2(0.0, 2.2)) - 1.25,
                         length(p - vec2(0.0, 6.0)) - 1.45);
        return max(d, -mark);
    }
    if (id == 8) return box(vec2(abs(p.x) - 4.2, p.y), vec2(2.2, 8.0), 1.0);
    if (id == 9) return triangle(vec2(p.y, 2.0 - p.x), 7.0) - 1.4;
    // Vehicle from above, heading to the right
    float d = box(p, vec2(12.0, 5.4), 3.0);
    d = max(d, -box(p - vec2(3.2, 0.0), vec2(1.7, 3.9), 0.9));
    return max(d, -box(p - vec2(-7.2, 0.0), vec2(1.1, 3.5), 0.7));
}

// ─── Coverage ───────────────────────────────────────────────────────────

float inside(float d) { return clamp(0.5 - d, 0.0, 1.0); }

// Four sub-pixel samples keep small text even; `range` is pixels per unit of
// texture distance, doubled because each sample stands for half a pixel.
float glyph(float range) {
    vec2 dx = dFdx(v_uv) * 0.25, dy = dFdy(v_uv) * 0.25;
    vec4 t = vec4(textureLod(u_atlas, v_uv - dx - dy, 0.0).r, textureLod(u_atlas, v_uv + dx - dy, 0.0).r,
                  textureLod(u_atlas, v_uv - dx + dy, 0.0).r, textureLod(u_atlas, v_uv + dx + dy, 0.0).r);
    return dot(clamp((t - 0.5) * range * 2.0 + 0.5, 0.0, 1.0), vec4(0.25));
}

// Below one 8-bit step: breaks up banding in the wide soft gradients.
float dither() {
    return fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) / 255.0;
}

void main() {
    vec4  color = v_color;
    float cover = 0.0;
    float noise = 0.0;

    if (v_kind == 0) {
        cover = glyph(v_b.x);
    } else if (v_kind == 1) {
        cover = inside(box(v_pos - v_a.xy, v_a.zw, v_b.x));
    } else if (v_kind == 2) {
        cover = inside(abs(length(v_pos - v_a.xy) - v_a.z) - v_a.w);
    } else if (v_kind == 3) {
        cover = inside(icon(int(v_a.w + 0.5), (v_pos - v_a.xy) / v_a.z) * v_a.z);
    } else {
        float depth = -box(v_pos - v_a.xy, v_a.xy, v_a.z * 3.0);
        float band  = inside(depth - v_a.z);
        float glow  = 1.0 - clamp((depth - v_a.z) / v_a.w, 0.0, 1.0);
        color = mix(vec4(v_color2.rgb, v_color2.a * glow * glow), v_color, band);
        cover = 1.0;
        noise = dither();
    }

    float alpha = color.a * cover;
    o_color = vec4(color.rgb * alpha + noise * alpha, alpha);
}
)glsl";

} // namespace adas::render::hud

#endif // ADAS_RENDER_HUD_HUD_SHADER_HPP
