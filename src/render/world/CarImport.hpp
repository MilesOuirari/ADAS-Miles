#ifndef ADAS_RENDER_WORLD_CAR_IMPORT_HPP
#define ADAS_RENDER_WORLD_CAR_IMPORT_HPP

/**
 * @file CarImport.hpp
 * @brief Reads the Kenney car kit (CC0) and gives its toy cars real proportions.
 *
 * Every triangle of the kit points at a single strip of a palette texture, and
 * the strips have fixed meanings: glass, headlight yellow, tail light red, trim
 * greys, body colours. The palette is therefore sampled once per vertex during
 * import, which also tells the renderer what is paint, glass or a lamp.
 */

#include "Vehicles.hpp"
#include "core/Logger.hpp"

#include "stb/stb_image.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#define TINYOBJLOADER_IMPLEMENTATION
#include "tinyobjloader/tiny_obj_loader.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <map>
#include <memory>
#include <string>

namespace adas::render::world {

class CarImporter {
public:
    explicit CarImporter(const Logger& log)
        : log_(log), directory_(assetPath("models/kenney_cars/Models/OBJ format/")) {
        int channels = 0;
        unsigned char* data = stbi_load((directory_ + "Textures/colormap.png").c_str(), &width_, &height_, &channels, 3);
        if (!data) { log_.error("Cannot read the car palette below " + directory_); return; }
        palette_.assign(data, data + static_cast<size_t>(width_) * static_cast<size_t>(height_) * 3);
        stbi_image_free(data);
    }

    /// False (after logging) if the model cannot be used; `out` is then untouched.
    boolean load(const std::string& name, Model& out) const {
        if (palette_.empty()) return false;
        tinyobj::attrib_t                attrib;
        std::vector<tinyobj::shape_t>    shapes;
        std::vector<tinyobj::material_t> materials;
        std::string warning, error;
        const std::string path = directory_ + name + ".obj";
        if (!tinyobj::LoadObj(&attrib, &shapes, &materials, &warning, &error, path.c_str(), directory_.c_str(), true) ||
            attrib.vertices.empty()) {
            log_.error("Cannot load model " + path + (error.empty() ? "" : ": " + error));
            return false;
        }

        // ─── Measure ───────────────────────────────────────────────────
        Shape shape;
        std::map<std::string, Bounds> wheels;
        for (const auto& s : shapes) {
            Bounds b;
            for (const auto& i : s.mesh.indices) b.add(position(attrib, i));
            shape.body.add(b.lo);
            shape.body.add(b.hi);
            if (isWheel(s.name)) wheels[s.name] = b;
        }
        if (wheels.size() != 4 || shape.body.hi.y <= 0.0f) {
            log_.error("Model " + path + " has no four wheel groups");
            return false;
        }
        for (const auto& [wheel, b] : wheels) {
            const float32 z = 0.5f * (b.lo.z + b.hi.z);
            shape.front_axle = std::max(shape.front_axle, z);
            shape.rear_axle  = std::min(shape.rear_axle, z);
        }
        shape.scale_y = kCarSize.y / shape.body.hi.y;
        shape.scale_x = kCarSize.z / (shape.body.hi.x - shape.body.lo.x);
        shape.layout();

        Model model;
        for (const auto& [wheel, b] : wheels) {
            const glm::vec3 c = 0.5f * (b.lo + b.hi);
            WheelMount m;
            m.radius = c.y * shape.scale_y;
            m.width  = 0.23f;
            m.pos    = { shape.forward(c.z), m.radius, (c.x > 0.0f ? -1.0f : 1.0f) * (0.5f * kCarSize.z - 0.5f * m.width - 0.07f) };
            m.steers = c.z > 0.0f;
            model.wheels.push_back(m);
        }

        // ─── Convert ───────────────────────────────────────────────────
        const int body_strip = dominantPaint(attrib, shapes);
        model.paint = toLinear(paletteAt(static_cast<float32>(2 * body_strip) / 16.0f + 0.03f, 0.70f));
        MeshBuilder mesh;
        std::map<int, Bounds> lamps;   // slot * 2 + side
        for (const auto& s : shapes) {
            if (isWheel(s.name)) continue;
            for (size_t f = 0; f + 2 < s.mesh.indices.size(); f += 3) {
                addTriangle(mesh, lamps, attrib, &s.mesh.indices[f], shape, body_strip);
            }
        }
        for (const auto& [key, b] : lamps) addLamps(mesh, model, static_cast<LampSlot>(key / 2), key % 2 == 1, b);
        mesh.weld();
        model.size = kCarSize;
        model.mesh.upload(mesh);
        out = std::move(model);
        return true;
    }

private:
    static constexpr glm::vec3 kCarSize{ 4.5f, 1.5f, 1.85f };   ///< Length, height, width

    struct Bounds {
        glm::vec3 lo{ 1e9f }, hi{ -1e9f };
        void add(const glm::vec3& p) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
    };

    /**
     * The kit's cars are 2.5 m long at 1.5 m width. Scaling the length evenly would
     * turn the wheel arches into slots, so arches keep the vertical scale and
     * the doors and overhangs between them take up the difference.
     */
    struct Shape {
        Bounds  body;
        float32 front_axle = -1e9f, rear_axle = 1e9f;
        float32 scale_x = 1.0f, scale_y = 1.0f;
        std::array<float32, 6> from{}, to{};

        void layout() {
            constexpr float32 arch = 0.36f, wheelbase = 0.595f;
            const float32 a = arch * scale_y * 1.10f;
            const float32 length = kCarSize.x, base = wheelbase * length;
            from = { body.lo.z, rear_axle - arch, rear_axle + arch, front_axle - arch, front_axle + arch, body.hi.z };
            // Overhangs share what is left in proportion to their original size.
            const float32 rear = std::max(from[1] - from[0], 0.01f), front = std::max(from[5] - from[4], 0.01f);
            const float32 rest = length - base - 2.0f * a;
            to[0] = -0.5f * length;
            to[1] = to[0] + rest * rear / (rear + front);
            to[2] = to[1] + 2.0f * a;
            to[3] = to[1] + base;
            to[4] = to[3] + 2.0f * a;
            to[5] = 0.5f * length;
        }
        size_t segment(float32 z) const {
            size_t i = 0;
            while (i < 4 && z > from[i + 1]) ++i;
            return i;
        }
        float32 stretch(float32 z) const { const size_t i = segment(z); return (to[i + 1] - to[i]) / (from[i + 1] - from[i]); }
        float32 forward(float32 z) const { const size_t i = segment(z); return to[i] + (z - from[i]) * stretch(z); }
        /// Kit frame (x left, y up, z forward) → local frame (forward, up, right).
        glm::vec3 convert(const glm::vec3& p) const { return { forward(p.z), p.y * scale_y, -p.x * scale_x }; }
    };

    static boolean isWheel(const std::string& name) {
        return name.rfind("wheel-front-", 0) == 0 || name.rfind("wheel-back-", 0) == 0;   // not the spare "wheel-back"
    }
    static glm::vec3 position(const tinyobj::attrib_t& a, const tinyobj::index_t& i) {
        const size_t k = 3 * static_cast<size_t>(i.vertex_index);
        return { a.vertices[k], a.vertices[k + 1], a.vertices[k + 2] };
    }
    static glm::vec2 texcoord(const tinyobj::attrib_t& a, const tinyobj::index_t& i) {
        if (i.texcoord_index < 0) return { 0.0f, 0.0f };
        const size_t k = 2 * static_cast<size_t>(i.texcoord_index);
        return { a.texcoords[k], 1.0f - a.texcoords[k + 1] };   // image rows run downwards
    }

    Rgb paletteAt(float32 u, float32 v) const {
        const int x = std::clamp(static_cast<int>(u * static_cast<float32>(width_)), 0, width_ - 1);
        const int y = std::clamp(static_cast<int>(v * static_cast<float32>(height_)), 0, height_ - 1);
        const size_t k = 3 * (static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x));
        return { palette_[k], palette_[k + 1], palette_[k + 2] };
    }

    // Palette cells: 8 colours per row (a flat and a graded strip each), 4 rows.
    struct Cell { int column, row; };
    static Cell cellOf(const glm::vec2& uv) {
        return { std::clamp(static_cast<int>(uv.x * 8.0f), 0, 7), std::clamp(static_cast<int>(uv.y * 4.0f), 0, 3) };
    }
    static constexpr int kPaintRow = 1, kTrimRow = 2, kTrimColumn = 2;
    static boolean isGlass(const Cell& c)     { return c.row == 3 && c.column == 0; }
    static boolean isHeadlight(const Cell& c) { return c.row == 3 && c.column == 1; }
    static boolean isTailLight(const Cell& c) { return c.row == 3 && c.column == 2; }

    static int dominantPaint(const tinyobj::attrib_t& a, const std::vector<tinyobj::shape_t>& shapes) {
        std::array<float32, 8> area{};
        for (const auto& s : shapes) {
            for (size_t f = 0; f + 2 < s.mesh.indices.size(); f += 3) {
                const auto* i = &s.mesh.indices[f];
                const Cell c = cellOf((texcoord(a, i[0]) + texcoord(a, i[1]) + texcoord(a, i[2])) / 3.0f);
                if (c.row != kPaintRow) continue;
                const glm::vec3 p = position(a, i[0]);
                area[static_cast<size_t>(c.column)] += glm::length(glm::cross(position(a, i[1]) - p, position(a, i[2]) - p));
            }
        }
        return static_cast<int>(std::max_element(area.begin(), area.end()) - area.begin());
    }

    void addTriangle(MeshBuilder& m, std::map<int, Bounds>& lamps, const tinyobj::attrib_t& a,
                     const tinyobj::index_t* i, const Shape& shape, int body_strip) const {
        const glm::vec3 centre = (position(a, i[0]) + position(a, i[1]) + position(a, i[2])) / 3.0f;
        const Cell cell = cellOf((texcoord(a, i[0]) + texcoord(a, i[1]) + texcoord(a, i[2])) / 3.0f);
        const boolean paint = cell.row == kPaintRow && cell.column == body_strip;
        const boolean head  = isHeadlight(cell) && centre.z > shape.front_axle;
        const boolean tail  = isTailLight(cell) && centre.z < shape.rear_axle && centre.y < 1.0f;

        if (paint)              m.material(Material::PAINT);
        else if (isGlass(cell)) m.material(Material::GLASS);
        else if (head)          m.lamp(LampSlot::HEAD);
        else if (tail)          m.lamp(LampSlot::TAIL);
        else                    m.material(Material::MATTE, 0, 0, 0.25f);
        m.ao(0.35f, 1.0f, 0.10f, 0.62f);

        const float32 stretch = shape.stretch(centre.z);
        const uint32  first   = static_cast<uint32>(m.vertices.size());
        for (int k = 0; k < 3; ++k) {
            const glm::vec3 p = shape.convert(position(a, i[k]));
            glm::vec3 n(0, 1, 0);
            if (i[k].normal_index >= 0) {
                const size_t q = 3 * static_cast<size_t>(i[k].normal_index);
                n = { a.normals[q + 2] / stretch, a.normals[q + 1] / shape.scale_y, -a.normals[q] / shape.scale_x };
            }
            const glm::vec2 uv = texcoord(a, i[k]);
            Rgb c = paletteAt(uv.x, uv.y);
            if (paint) {
                // Keep the strip's gradient as brightness; the hue comes from the instance.
                const uint8 value = std::max({ c[0], c[1], c[2] });
                c = { value, value, value };
            } else if (isGlass(cell)) {
                c = mixed(scaled(c, 0.30f), rgb(0x1E2A36), 0.45f);
            }
            else if (cell.row == kTrimRow && cell.column == kTrimColumn) {
                c = scaled(c, 0.66f);   // under neutral light the lilac cladding outshines the paint
            }
            m.color(c);
            m.vertex(p, glm::length(n) > 1e-4f ? n : glm::vec3(0, 1, 0));
            if (head || tail) {
                lamps[(head ? 0 : 2) + (p.z > 0.0f ? 1 : 0)].add(p);
            }
        }
        m.indices.insert(m.indices.end(), { first, first + 1, first + 2 });
    }

    /// The kit has no indicators: the outer third of every lamp becomes one.
    static void addLamps(MeshBuilder& m, Model& model, LampSlot slot, boolean right, const Bounds& b) {
        const glm::vec3 c     = 0.5f * (b.lo + b.hi);
        const boolean   front = slot == LampSlot::HEAD;
        const float32   out   = right ? b.hi.z : b.lo.z;
        const float32   width = 0.34f * (b.hi.z - b.lo.z);
        const float32   x     = front ? b.hi.x : b.lo.x;
        const LampSlot  turn  = right ? LampSlot::INDICATOR_RIGHT : LampSlot::INDICATOR_LEFT;
        const float32   z0    = right ? out - width : out - 0.02f, z1 = right ? out + 0.02f : out + width;
        m.noAo().color(front ? rgb(0xE8B45A) : rgb(0xB4532A)).lamp(turn);
        m.box({ x - 0.02f, b.lo.y - 0.005f, z0 }, { x + 0.02f, b.hi.y + 0.005f, z1 }, true);
        model.lamps.push_back({ { x, c.y, c.z }, slot, 0.13f });
        model.lamps.push_back({ { x, c.y, 0.5f * (z0 + z1) }, turn, 0.11f });
    }

    const Logger&              log_;
    std::string                directory_;
    std::vector<unsigned char> palette_;
    int                        width_ = 0, height_ = 0;
};

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_CAR_IMPORT_HPP
