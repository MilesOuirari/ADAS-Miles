#ifndef ADAS_RENDER_HUD_FONT_ATLAS_HPP
#define ADAS_RENDER_HUD_FONT_ATLAS_HPP

/**
 * @file FontAtlas.hpp
 * @brief Bakes the HUD typefaces into one signed-distance-field texture.
 *
 * stb_truetype parses the font files, but two of its helpers do not cover
 * Inter: stbtt_GetGlyphSDF() skips the cubic curves of OpenType/CFF outlines,
 * and stbtt_GetGlyphKernAdvance() does not follow GPOS extension lookups. Both
 * jobs are done here instead, on top of the outlines stb delivers.
 */

#include "core/Logger.hpp"
#include "core/TypeDefs.hpp"
#include "render/GlUtil.hpp"
#include "stb/stb_truetype.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace adas::render::hud {

/// The three typographic voices of the HUD.
enum class Face : uint8 {
    TEXT,      ///< Inter Regular — running text
    STRONG,    ///< Inter SemiBold — headlines, labels
    DISPLAY,   ///< Inter Display SemiBold — large numerals only
    COUNT
};

/// Reads one code point and advances `i`. Malformed input yields U+FFFD.
inline uint32 nextCodepoint(std::string_view s, size_t& i) {
    constexpr uint32 kReplacement = 0xFFFD;
    const auto   byte  = [&s](size_t k) { return static_cast<uint8>(s[k]); };
    const uint32 first = byte(i++);
    if (first < 0x80) return first;

    int    extra = 0;
    uint32 cp    = 0;
    if      ((first & 0xE0) == 0xC0) { extra = 1; cp = first & 0x1F; }
    else if ((first & 0xF0) == 0xE0) { extra = 2; cp = first & 0x0F; }
    else if ((first & 0xF8) == 0xF0) { extra = 3; cp = first & 0x07; }
    else return kReplacement;

    for (; extra > 0; --extra) {
        if (i >= s.size() || (byte(i) & 0xC0) != 0x80) return kReplacement;
        cp = (cp << 6) | (byte(i++) & 0x3F);
    }
    return cp;
}

inline boolean isDigit(uint32 cp) { return cp >= '0' && cp <= '9'; }

class FontAtlas {
public:
    /// All lengths in em, so they scale with the font size. y points down,
    /// the origin is the pen position on the baseline.
    struct Glyph {
        float32 x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;   ///< Quad including the field's margin
        float32 u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
        float32 advance = 0.0f;
        int     index   = 0;         ///< Row/column in the kerning table
        boolean visible = false;     ///< false for blanks
    };

    FontAtlas() = default;
    ~FontAtlas() { if (texture_) glDeleteTextures(1, &texture_); }
    FontAtlas(const FontAtlas&) = delete;
    FontAtlas& operator=(const FontAtlas&) = delete;

    /// Returns false when no typeface at all could be loaded.
    bool init() {
        const Logger log("HudRenderer");
        std::vector<Bitmap> bitmaps;

        constexpr std::array<const char*, kFaces> kFiles = {
            "fonts/Inter-Regular.otf", "fonts/Inter-SemiBold.otf", "fonts/InterDisplay-SemiBold.otf" };
        boolean any = false;
        for (size_t f = 0; f < kFaces; ++f) {
            const boolean numerals = static_cast<Face>(f) == Face::DISPLAY;
            faces_[f].em_px = numerals ? 128.0f : 60.0f;
            const std::string path = assetPath(kFiles[f]);
            if (loadFace(path, f, numerals ? numeralSet() : textSet(), bitmaps)) any = true;
            else log.error("Cannot load font " + path);
        }
        if (!any) {
            log.error("No HUD font available — instruments are drawn without text");
            return false;
        }

        // One missing weight must not silence part of the HUD.
        for (size_t f = 0; f < kFaces; ++f) {
            source_[f] = f;
            for (size_t other = 0; other < kFaces && faces_[source_[f]].glyphs.empty(); ++other) {
                source_[f] = other;
            }
        }
        upload(bitmaps);
        return true;
    }

    GLuint texture() const { return texture_; }

    /// Texture distance [0..1] → em, for a glyph of this face.
    float32 distanceRange(Face f) const { return 2.0f * kSpread / face(f).em_px; }

    const Glyph* find(Face f, uint32 cp) const {
        const auto& glyphs = face(f).glyphs;
        auto it = glyphs.find(cp);
        if (it == glyphs.end()) it = glyphs.find('?');
        return it == glyphs.end() ? nullptr : &it->second;
    }

    float32 kerning(Face f, const Glyph& left, const Glyph& right) const {
        const FaceData& d = face(f);
        const size_t n = d.glyphs.size();
        return d.kerning[static_cast<size_t>(left.index) * n + static_cast<size_t>(right.index)];
    }

    /// Fixed advance for digits, so that a changing number does not move.
    float32 digitAdvance(Face f) const { return face(f).digit_advance; }

private:
    static constexpr size_t  kFaces  = static_cast<size_t>(Face::COUNT);
    static constexpr float32 kSpread = 8.0f;     ///< Field reaches this far from the outline [atlas px]
    static constexpr int     kAtlasWidth = 2048;

    struct FaceData {
        float32 em_px         = 1.0f;
        float32 digit_advance = 0.0f;
        std::unordered_map<uint32, Glyph> glyphs;
        std::vector<float32> kerning;            ///< n × n, em
    };

    struct Bitmap {
        size_t face = 0;
        uint32 cp   = 0;
        int    w    = 0, h = 0;
        std::vector<uint8> texels;
    };

    struct Segment { float32 x0, y0, x1, y1; };

    std::array<FaceData, kFaces> faces_{};
    std::array<size_t, kFaces>   source_{};      ///< Face that actually supplies the glyphs
    GLuint texture_ = 0;

    const FaceData& face(Face f) const { return faces_[source_[static_cast<size_t>(f)]]; }

    // ─── Character sets ────────────────────────────────────────────────

    static std::vector<uint32> textSet() {
        std::vector<uint32> set;
        for (uint32 c = 0x20; c < 0x7F; ++c)  set.push_back(c);
        for (uint32 c = 0xA0; c <= 0xFF; ++c) set.push_back(c);          // Latin-1: umlauts, °, ·, ×
        for (uint32 c : { 0x2013u, 0x2014u, 0x2018u, 0x2019u, 0x201Cu, 0x201Du, 0x201Eu, 0x2026u,
                          0x2190u, 0x2191u, 0x2192u, 0x2193u, 0x2212u, 0x2248u, 0x2264u, 0x2265u }) {
            set.push_back(c);
        }
        return set;
    }

    static std::vector<uint32> numeralSet() {
        std::vector<uint32> set;
        for (const char c : std::string_view("0123456789 .,+-?kmhs/")) set.push_back(static_cast<uint8>(c));
        set.push_back(0x2013u);
        return set;
    }

    // ─── Baking ────────────────────────────────────────────────────────

    bool loadFace(const std::string& path, size_t face_index, const std::vector<uint32>& set,
                  std::vector<Bitmap>& bitmaps) {
        std::ifstream in(path, std::ios::binary);
        const std::vector<unsigned char> file((std::istreambuf_iterator<char>(in)),
                                              std::istreambuf_iterator<char>());
        stbtt_fontinfo info{};
        if (file.empty() || !stbtt_InitFont(&info, file.data(), 0)) return false;

        FaceData&     data    = faces_[face_index];
        const float32 to_em   = stbtt_ScaleForMappingEmToPixels(&info, 1.0f);
        std::vector<int> glyph_ids;

        for (const uint32 cp : set) {
            const int id = stbtt_FindGlyphIndex(&info, static_cast<int>(cp));
            if (id == 0 || data.glyphs.count(cp)) continue;

            int advance = 0, bearing = 0;
            stbtt_GetGlyphHMetrics(&info, id, &advance, &bearing);
            Glyph g;
            g.advance = static_cast<float32>(advance) * to_em;
            g.index   = static_cast<int>(glyph_ids.size());
            glyph_ids.push_back(id);
            if (isDigit(cp)) data.digit_advance = std::max(data.digit_advance, g.advance);

            const auto outline = flatten(info, id, to_em * data.em_px);
            if (!outline.empty()) {
                Bitmap b = bake(outline, data.em_px, g);
                b.face = face_index;
                b.cp   = cp;
                bitmaps.push_back(std::move(b));
            }
            data.glyphs.emplace(cp, g);
        }
        // Large numerals look gappy on the full width of the widest digit.
        if (static_cast<Face>(face_index) == Face::DISPLAY) data.digit_advance *= 0.965f;
        buildKerning(info, file, glyph_ids, to_em, data.kerning);
        return !data.glyphs.empty();
    }

    /// Outline as straight segments in atlas pixels, y down.
    static std::vector<Segment> flatten(const stbtt_fontinfo& info, int id, float32 scale) {
        stbtt_vertex* v = nullptr;
        const int n = stbtt_GetGlyphShape(&info, id, &v);
        std::vector<Segment> out;
        float32 px = 0.0f, py = 0.0f;
        const auto lineTo = [&out, &px, &py](float32 x, float32 y) {
            if (x != px || y != py) out.push_back({ px, py, x, y });
            px = x; py = y;
        };
        for (int i = 0; i < n; ++i) {
            const float32 x  = static_cast<float32>(v[i].x) * scale,  y  = -static_cast<float32>(v[i].y) * scale;
            const float32 ax = static_cast<float32>(v[i].cx) * scale, ay = -static_cast<float32>(v[i].cy) * scale;
            const float32 bx = static_cast<float32>(v[i].cx1) * scale, by = -static_cast<float32>(v[i].cy1) * scale;
            const float32 sx = px, sy = py;
            // Enough steps that the chord stays within ~0.02 px of the curve.
            const int steps = std::clamp(static_cast<int>(std::sqrt(std::hypot(x - sx, y - sy)) * 2.5f), 4, 24);
            switch (v[i].type) {
                case STBTT_vmove:  px = x; py = y; break;
                case STBTT_vline:  lineTo(x, y);   break;
                case STBTT_vcurve:
                    for (int k = 1; k <= steps; ++k) {
                        const float32 t = static_cast<float32>(k) / static_cast<float32>(steps), u = 1.0f - t;
                        lineTo(u * u * sx + 2.0f * u * t * ax + t * t * x,
                               u * u * sy + 2.0f * u * t * ay + t * t * y);
                    }
                    break;
                case STBTT_vcubic:
                    for (int k = 1; k <= steps; ++k) {
                        const float32 t = static_cast<float32>(k) / static_cast<float32>(steps), u = 1.0f - t;
                        const float32 b0 = u * u * u, b1 = 3.0f * u * u * t, b2 = 3.0f * u * t * t, b3 = t * t * t;
                        lineTo(b0 * sx + b1 * ax + b2 * bx + b3 * x, b0 * sy + b1 * ay + b2 * by + b3 * y);
                    }
                    break;
                default: break;
            }
        }
        stbtt_FreeShape(&info, v);
        return out;
    }

    /// Exact signed distance field of the outline; fills in the glyph's quad.
    static Bitmap bake(const std::vector<Segment>& outline, float32 em_px, Glyph& g) {
        float32 min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
        for (const Segment& s : outline) {
            min_x = std::min({ min_x, s.x0, s.x1 });  max_x = std::max({ max_x, s.x0, s.x1 });
            min_y = std::min({ min_y, s.y0, s.y1 });  max_y = std::max({ max_y, s.y0, s.y1 });
        }
        const int left = static_cast<int>(std::floor(min_x - kSpread)) - 1;
        const int top  = static_cast<int>(std::floor(min_y - kSpread)) - 1;
        Bitmap b;
        b.w = static_cast<int>(std::ceil(max_x + kSpread)) + 1 - left;
        b.h = static_cast<int>(std::ceil(max_y + kSpread)) + 1 - top;

        g.visible = true;
        g.x0 = static_cast<float32>(left) / em_px;
        g.y0 = static_cast<float32>(top) / em_px;
        g.x1 = static_cast<float32>(left + b.w) / em_px;
        g.y1 = static_cast<float32>(top + b.h) / em_px;

        // Unsigned distance: each segment only touches the texels it can reach.
        const size_t w = static_cast<size_t>(b.w);
        std::vector<float32> dist2(w * static_cast<size_t>(b.h), kSpread * kSpread);
        const auto cx = [left](int i) { return static_cast<float32>(left + i) + 0.5f; };
        const auto cy = [top](int j)  { return static_cast<float32>(top + j) + 0.5f; };
        for (const Segment& s : outline) {
            const float32 dx = s.x1 - s.x0, dy = s.y1 - s.y0;
            const float32 inv = 1.0f / (dx * dx + dy * dy);
            const int i0 = std::max(0, static_cast<int>(std::min(s.x0, s.x1) - kSpread) - left - 1);
            const int i1 = std::min(b.w - 1, static_cast<int>(std::max(s.x0, s.x1) + kSpread) - left + 1);
            const int j0 = std::max(0, static_cast<int>(std::min(s.y0, s.y1) - kSpread) - top - 1);
            const int j1 = std::min(b.h - 1, static_cast<int>(std::max(s.y0, s.y1) + kSpread) - top + 1);
            for (int j = j0; j <= j1; ++j) {
                for (int i = i0; i <= i1; ++i) {
                    const float32 qx = cx(i) - s.x0, qy = cy(j) - s.y0;
                    const float32 t  = std::clamp((qx * dx + qy * dy) * inv, 0.0f, 1.0f);
                    const float32 ex = qx - t * dx, ey = qy - t * dy;
                    float32& d = dist2[static_cast<size_t>(j) * w + static_cast<size_t>(i)];
                    d = std::min(d, ex * ex + ey * ey);
                }
            }
        }

        // Sign: non-zero winding along each row of texel centres.
        b.texels.resize(dist2.size());
        std::vector<std::pair<float32, int>> crossings;
        for (int j = 0; j < b.h; ++j) {
            const float32 y = cy(j);
            crossings.clear();
            for (const Segment& s : outline) {
                if ((s.y0 <= y) == (s.y1 <= y)) continue;
                const float32 x = s.x0 + (y - s.y0) / (s.y1 - s.y0) * (s.x1 - s.x0);
                crossings.emplace_back(x, s.y0 <= y ? 1 : -1);
            }
            std::sort(crossings.begin(), crossings.end());
            size_t next = 0;
            int winding = 0;
            for (int i = 0; i < b.w; ++i) {
                for (; next < crossings.size() && crossings[next].first <= cx(i); ++next) {
                    winding += crossings[next].second;
                }
                const size_t  k = static_cast<size_t>(j) * w + static_cast<size_t>(i);
                const float32 d = winding != 0 ? std::sqrt(dist2[k]) : -std::sqrt(dist2[k]);
                b.texels[k] = static_cast<uint8>(std::lround((0.5f + 0.5f * d / kSpread) * 255.0f));
            }
        }
        return b;
    }

    /// Shelf-packs all bitmaps and uploads the texture once.
    void upload(std::vector<Bitmap>& bitmaps) {
        std::sort(bitmaps.begin(), bitmaps.end(),
                  [](const Bitmap& a, const Bitmap& b) { return a.h > b.h; });
        std::vector<std::pair<int, int>> origin;
        int x = 0, y = 0, shelf = 0;
        for (const Bitmap& b : bitmaps) {
            if (x + b.w > kAtlasWidth) { x = 0; y += shelf; shelf = 0; }
            origin.emplace_back(x, y);
            x += b.w;
            shelf = std::max(shelf, b.h);
        }
        const int height = y + shelf;

        std::vector<uint8> pixels(static_cast<size_t>(kAtlasWidth) * static_cast<size_t>(height), 0);
        for (size_t k = 0; k < bitmaps.size(); ++k) {
            const Bitmap& b = bitmaps[k];
            const auto [ox, oy] = origin[k];
            for (int j = 0; j < b.h; ++j) {
                std::memcpy(&pixels[static_cast<size_t>(oy + j) * kAtlasWidth + static_cast<size_t>(ox)],
                            &b.texels[static_cast<size_t>(j) * static_cast<size_t>(b.w)],
                            static_cast<size_t>(b.w));
            }
            Glyph& g = faces_[b.face].glyphs.at(b.cp);
            g.u0 = static_cast<float32>(ox) / kAtlasWidth;
            g.u1 = static_cast<float32>(ox + b.w) / kAtlasWidth;
            g.v0 = static_cast<float32>(oy) / static_cast<float32>(height);
            g.v1 = static_cast<float32>(oy + b.h) / static_cast<float32>(height);
        }

        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kAtlasWidth, height, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    // ─── Kerning (GPOS) ────────────────────────────────────────────────

    /// Bounds-checked big-endian reader; reads past the end yield 0.
    struct Reader {
        const std::vector<unsigned char>& bytes;
        int u16(size_t at) const {
            return at + 1 < bytes.size() ? (bytes[at] << 8) | bytes[at + 1] : 0;
        }
        int    s16(size_t at) const { return static_cast<sint16>(u16(at)); }
        size_t u32(size_t at) const {
            return (static_cast<size_t>(u16(at)) << 16) | static_cast<size_t>(u16(at + 2));
        }
        size_t offset(size_t base, size_t field) const { return base + static_cast<size_t>(u16(base + field)); }
    };

    static int coverageIndex(const Reader& r, size_t table, int glyph) {
        const int format = r.u16(table), count = r.u16(table + 2);
        for (int i = 0; i < count; ++i) {
            const size_t rec = table + 4 + static_cast<size_t>(i) * (format == 1 ? 2 : 6);
            if (format == 1) {
                if (r.u16(rec) == glyph) return i;
            } else if (glyph >= r.u16(rec) && glyph <= r.u16(rec + 2)) {
                return r.u16(rec + 4) + glyph - r.u16(rec);
            }
        }
        return -1;
    }

    static int glyphClass(const Reader& r, size_t table, int glyph) {
        if (r.u16(table) == 1) {
            const int first = r.u16(table + 2);
            const boolean inside = glyph >= first && glyph < first + r.u16(table + 4);
            return inside ? r.u16(table + 6 + static_cast<size_t>(glyph - first) * 2) : 0;
        }
        const int count = r.u16(table + 2);
        for (int i = 0; i < count; ++i) {
            const size_t rec = table + 4 + static_cast<size_t>(i) * 6;
            if (glyph >= r.u16(rec) && glyph <= r.u16(rec + 2)) return r.u16(rec + 4);
        }
        return 0;
    }

    /// Adds the pair adjustments of one PairPos subtable to every pair that no
    /// earlier subtable of the same lookup has settled.
    static void applyPairPos(const Reader& r, size_t table, const std::vector<int>& ids, float32 to_em,
                             std::vector<float32>& kerning, std::vector<boolean>& settled) {
        const size_t n       = ids.size();
        const int    format1 = r.u16(table + 4), format2 = r.u16(table + 6);
        if (!(format1 & 0x4)) return;                            // no horizontal advance in here
        const auto fields = [](int f) { size_t c = 0; for (; f; f >>= 1) c += static_cast<size_t>(f & 1); return c; };
        const size_t advance_at = fields(format1 & 0x3) * 2;     // placements come first
        const size_t record     = (fields(format1) + fields(format2)) * 2;
        const size_t coverage   = r.offset(table, 2);

        std::vector<int> class2;
        if (r.u16(table) == 2) {
            for (const int id : ids) class2.push_back(glyphClass(r, r.offset(table, 10), id));
        }
        for (size_t a = 0; a < n; ++a) {
            const int row = coverageIndex(r, coverage, ids[a]);
            if (row < 0) continue;

            if (r.u16(table) == 1) {
                const size_t set   = r.offset(table, 10 + static_cast<size_t>(row) * 2);
                const int    pairs = r.u16(set);
                for (int p = 0; p < pairs; ++p) {
                    const size_t rec    = set + 2 + static_cast<size_t>(p) * (2 + record);
                    const int    second = r.u16(rec);
                    for (size_t b = 0; b < n; ++b) {
                        if (ids[b] != second || settled[a * n + b]) continue;
                        kerning[a * n + b] += static_cast<float32>(r.s16(rec + 2 + advance_at)) * to_em;
                        settled[a * n + b] = true;
                    }
                }
            } else {
                const int    class1 = glyphClass(r, r.offset(table, 8), ids[a]);
                const size_t stride = static_cast<size_t>(r.u16(table + 14)) * record;
                for (size_t b = 0; b < n; ++b) {
                    if (settled[a * n + b]) continue;
                    const size_t rec = table + 16 + static_cast<size_t>(class1) * stride +
                                       static_cast<size_t>(class2[b]) * record;
                    kerning[a * n + b] += static_cast<float32>(r.s16(rec + advance_at)) * to_em;
                    settled[a * n + b] = true;
                }
            }
        }
    }

    static void buildKerning(const stbtt_fontinfo& info, const std::vector<unsigned char>& file,
                             const std::vector<int>& ids, float32 to_em, std::vector<float32>& kerning) {
        kerning.assign(ids.size() * ids.size(), 0.0f);
        if (info.gpos <= 0) return;
        const Reader r{ file };
        const size_t gpos     = static_cast<size_t>(info.gpos);
        const size_t features = r.offset(gpos, 6);
        const size_t lookups  = r.offset(gpos, 8);

        // Every script/language lists the same kerning lookups; apply each once.
        std::vector<int> kern_lookups;
        for (int f = 0; f < r.u16(features); ++f) {
            const size_t rec = features + 2 + static_cast<size_t>(f) * 6;
            if (r.u32(rec) != 0x6B65726Eu) continue;             // 'kern'
            const size_t feature = features + static_cast<size_t>(r.u16(rec + 4));
            for (int k = 0; k < r.u16(feature + 2); ++k) {
                const int index = r.u16(feature + 4 + static_cast<size_t>(k) * 2);
                if (std::find(kern_lookups.begin(), kern_lookups.end(), index) == kern_lookups.end()) {
                    kern_lookups.push_back(index);
                }
            }
        }
        for (const int index : kern_lookups) {
            const size_t lookup = r.offset(lookups, 2 + static_cast<size_t>(index) * 2);
            std::vector<boolean> settled(kerning.size(), false);
            for (int k = 0; k < r.u16(lookup + 4); ++k) {
                size_t table = r.offset(lookup, 6 + static_cast<size_t>(k) * 2);
                int    type  = r.u16(lookup);
                if (type == 9) {                                 // extension: 32-bit offset to the real one
                    type   = r.u16(table + 2);
                    table += r.u32(table + 4);
                }
                if (type == 2) applyPairPos(r, table, ids, to_em, kerning, settled);
            }
        }
    }
};

} // namespace adas::render::hud

#endif // ADAS_RENDER_HUD_FONT_ATLAS_HPP
