#ifndef ADAS_RENDER_HUD_CANVAS_HPP
#define ADAS_RENDER_HUD_CANVAS_HPP

/**
 * @file Canvas.hpp
 * @brief Immediate-mode 2D drawing: every shape and glyph is one instanced quad.
 *
 * Coordinates are framebuffer pixels, origin top-left, y down. Shapes are
 * signed distance functions evaluated in the fragment shader, so edges are
 * anti-aliased analytically at any resolution. Quads are blended in the order
 * they were added, and a whole frame goes out in a single draw call.
 */

#include "render/GlUtil.hpp"
#include "FontAtlas.hpp"
#include "HudShader.hpp"

#include <cstddef>

namespace adas::render::hud {

/// Straight (not premultiplied) sRGB colour.
struct Color {
    float32 r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;

    constexpr Color withAlpha(float32 alpha) const { return { r, g, b, alpha }; }
};

constexpr Color rgb(uint32 hex, float32 alpha = 1.0f) {
    return { static_cast<float32>((hex >> 16) & 0xFF) / 255.0f,
             static_cast<float32>((hex >> 8) & 0xFF) / 255.0f,
             static_cast<float32>(hex & 0xFF) / 255.0f, alpha };
}

inline Color mix(const Color& a, const Color& b, float32 t) {
    return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t };
}

/// Order must match icon() in HudShader.hpp.
enum class Icon : uint8 {
    WHEEL, WHEEL_OFF, CRUISE, FOLLOW, STOP, LANE_RIGHT, LANE_LEFT, WARNING, HOLD, PLAY, CAR_TOP
};

enum class Align : uint8 { LEFT, CENTER, RIGHT };

struct TextStyle {
    Face    face    = Face::TEXT;
    float32 size    = 14.0f;                    ///< em size [px]
    Color   color   = {};
    Align   align   = Align::LEFT;
    boolean tabular = false;                    ///< Digits on a fixed advance: for numbers that change
    boolean snapped = true;                     ///< Baseline on a whole pixel; off for text that glides
};

class Canvas {
public:
    Canvas() = default;
    ~Canvas() {
        if (vbo_) glDeleteBuffers(1, &vbo_);
        if (vao_) glDeleteVertexArrays(1, &vao_);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    bool init() {
        if (!shader_.build("hud", kHudVertexShader, kHudFragmentShader)) return false;
        has_font_ = font_.init();

        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &vbo_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        attribute(0, 4, offsetof(Quad, x0));
        attribute(1, 4, offsetof(Quad, a));
        attribute(2, 4, offsetof(Quad, b));
        attribute(3, 4, offsetof(Quad, color));
        attribute(4, 4, offsetof(Quad, color2));
        attribute(5, 1, offsetof(Quad, kind));
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        return true;
    }

    // ─── Frame ─────────────────────────────────────────────────────────

    void begin(int width, int height) {
        width_   = static_cast<float32>(width);
        height_  = static_cast<float32>(height);
        opacity_ = 1.0f;
        quads_.clear();
    }

    /// Draws everything added since begin() and restores the GL state it touched.
    void end() {
        if (quads_.empty()) return;
        const StateGuard guard;
        glViewport(0, 0, static_cast<GLsizei>(width_), static_cast<GLsizei>(height_));
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_FRAMEBUFFER_SRGB);         // colours here are display-referred already
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        shader_.use();
        shader_.set("u_viewport", glm::vec2(width_, height_));
        shader_.set("u_atlas", 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, font_.texture());

        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quads_.size() * sizeof(Quad)),
                     quads_.data(), GL_STREAM_DRAW);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(quads_.size()));
    }

    float32 width()  const { return width_; }
    float32 height() const { return height_; }

    /// Multiplies the alpha of everything added from now on.
    void setOpacity(float32 opacity) { opacity_ = opacity; }

    // ─── Shapes ────────────────────────────────────────────────────────

    void rect(float32 x, float32 y, float32 w, float32 h, const Color& c, float32 radius = 0.0f) {
        const float32 hx = 0.5f * w, hy = 0.5f * h;
        add(ROUND_RECT, x - 1.0f, y - 1.0f, x + w + 1.0f, y + h + 1.0f,
            { x + hx, y + hy, hx, hy }, { std::min({ radius, hx, hy }), 0.0f, 0.0f, 0.0f }, c, c);
    }

    void disc(float32 cx, float32 cy, float32 r, const Color& c) {
        rect(cx - r, cy - r, 2.0f * r, 2.0f * r, c, r);
    }

    /// `r` is the centre line of the stroke.
    void ring(float32 cx, float32 cy, float32 r, float32 stroke, const Color& c) {
        const float32 e = r + 0.5f * stroke + 1.0f;
        add(RING, cx - e, cy - e, cx + e, cy + e, { cx, cy, r, 0.5f * stroke }, {}, c, c);
    }

    void icon(Icon id, float32 cx, float32 cy, float32 size, const Color& c) {
        const float32 e = 0.5f * size + 1.0f;
        add(ICON, cx - e, cy - e, cx + e, cy + e,
            { cx, cy, size / 24.0f, static_cast<float32>(id) }, {}, c, c);
    }

    /// Solid band along the screen edge with a glow fading inwards.
    void edgeBand(float32 band, float32 glow, const Color& band_color, const Color& glow_color) {
        const float32 r = band + glow;
        const float32 bounds[4][4] = { { 0.0f, 0.0f, width_, r },
                                       { 0.0f, height_ - r, width_, height_ },
                                       { 0.0f, r, r, height_ - r },
                                       { width_ - r, r, width_, height_ - r } };
        for (const auto& q : bounds) {          // only the border: the middle of the screen costs nothing
            add(EDGE_BAND, q[0], q[1], q[2], q[3], { 0.5f * width_, 0.5f * height_, band, glow }, {},
                band_color, glow_color);
        }
    }

    // ─── Text ──────────────────────────────────────────────────────────

    float32 textWidth(std::string_view text, const TextStyle& style) const {
        return layout(text, style, [](const FontAtlas::Glyph&, float32) {});
    }

    /// `y` is the baseline. Returns the advance width.
    float32 text(std::string_view text, float32 x, float32 y, const TextStyle& style) {
        if (style.align != Align::LEFT) {
            const float32 w = textWidth(text, style);
            x -= style.align == Align::CENTER ? 0.5f * w : w;
        }
        if (style.snapped) y = std::round(y);
        const float32 size  = style.size;
        const float32 range = has_font_ ? font_.distanceRange(style.face) * size : 0.0f;
        return layout(text, style, [&](const FontAtlas::Glyph& g, float32 pen) {
            add(GLYPH, x + pen + g.x0 * size, y + g.y0 * size, x + pen + g.x1 * size, y + g.y1 * size,
                { g.u0, g.v0, g.u1, g.v1 }, { range, 0.0f, 0.0f, 0.0f }, style.color, style.color);
        });
    }

    /// Shortens `text` with an ellipsis so that it is at most `max_width` wide.
    std::string fit(const std::string& text, const TextStyle& style, float32 max_width) const {
        if (textWidth(text, style) <= max_width) return text;
        std::string cut = text;
        while (!cut.empty()) {
            while (!cut.empty() && (static_cast<uint8>(cut.back()) & 0xC0) == 0x80) cut.pop_back();
            if (!cut.empty()) cut.pop_back();
            while (!cut.empty() && cut.back() == ' ') cut.pop_back();
            if (textWidth(cut + "…", style) <= max_width) break;
        }
        return cut + "…";
    }

private:
    /// Order must match the kinds in HudShader.hpp.
    enum Kind : int { GLYPH, ROUND_RECT, RING, ICON, EDGE_BAND };

    using Vec4 = std::array<float32, 4>;

    struct Quad {
        float32 x0, y0, x1, y1;
        Vec4    a, b;                           ///< Shape parameters, meaning depends on the kind
        Color   color, color2;
        float32 kind;
    };

    /// Puts back whatever the rest of the frame had configured.
    class StateGuard {
    public:
        StateGuard() {
            for (size_t i = 0; i < kCaps.size(); ++i) enabled_[i] = glIsEnabled(kCaps[i]);
            glGetIntegerv(GL_BLEND_SRC_RGB, &src_rgb_);
            glGetIntegerv(GL_BLEND_DST_RGB, &dst_rgb_);
            glGetIntegerv(GL_BLEND_SRC_ALPHA, &src_alpha_);
            glGetIntegerv(GL_BLEND_DST_ALPHA, &dst_alpha_);
            glGetIntegerv(GL_VIEWPORT, viewport_.data());
        }
        ~StateGuard() {
            for (size_t i = 0; i < kCaps.size(); ++i) (enabled_[i] ? glEnable : glDisable)(kCaps[i]);
            glBlendFuncSeparate(static_cast<GLenum>(src_rgb_), static_cast<GLenum>(dst_rgb_),
                                static_cast<GLenum>(src_alpha_), static_cast<GLenum>(dst_alpha_));
            glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindTexture(GL_TEXTURE_2D, 0);
            glUseProgram(0);
        }
        StateGuard(const StateGuard&) = delete;
        StateGuard& operator=(const StateGuard&) = delete;

    private:
        static constexpr std::array<GLenum, 5> kCaps = {
            GL_DEPTH_TEST, GL_CULL_FACE, GL_SCISSOR_TEST, GL_FRAMEBUFFER_SRGB, GL_BLEND };
        std::array<GLboolean, 5> enabled_{};
        std::array<GLint, 4>     viewport_{};
        GLint src_rgb_ = 0, dst_rgb_ = 0, src_alpha_ = 0, dst_alpha_ = 0;
    };

    Shader    shader_;
    FontAtlas font_;
    boolean   has_font_ = false;
    GLuint    vao_ = 0, vbo_ = 0;
    std::vector<Quad> quads_;
    float32   width_ = 0.0f, height_ = 0.0f, opacity_ = 1.0f;

    static void attribute(GLuint index, GLint components, size_t offset) {
        glEnableVertexAttribArray(index);
        glVertexAttribPointer(index, components, GL_FLOAT, GL_FALSE, sizeof(Quad),
                              reinterpret_cast<const void*>(offset));
        glVertexAttribDivisor(index, 1);
    }

    void add(Kind kind, float32 x0, float32 y0, float32 x1, float32 y1,
             const Vec4& a, const Vec4& b, Color c, Color c2) {
        c.a  *= opacity_;
        c2.a *= opacity_;
        if (c.a <= 0.002f && c2.a <= 0.002f) return;
        quads_.push_back({ x0, y0, x1, y1, a, b, c, c2, static_cast<float32>(kind) });
    }

    /// Walks the text and reports each visible glyph with its pen position.
    template <typename Emit>
    float32 layout(std::string_view text, const TextStyle& style, Emit&& emit) const {
        if (!has_font_) return 0.0f;
        const float32 digit = font_.digitAdvance(style.face);
        const FontAtlas::Glyph* previous = nullptr;
        float32 pen = 0.0f;
        for (size_t i = 0; i < text.size();) {
            const uint32 cp = nextCodepoint(text, i);
            const FontAtlas::Glyph* g = font_.find(style.face, cp);
            if (!g) continue;
            if (style.tabular && isDigit(cp)) {
                if (g->visible) emit(*g, (pen + 0.5f * (digit - g->advance)) * style.size);
                pen += digit;
                previous = nullptr;             // kerning would undo the fixed advance
                continue;
            }
            if (previous) pen += font_.kerning(style.face, *previous, *g);
            if (g->visible) emit(*g, pen * style.size);
            pen += g->advance;
            previous = g;
        }
        return pen * style.size;
    }
};

} // namespace adas::render::hud

#endif // ADAS_RENDER_HUD_CANVAS_HPP
