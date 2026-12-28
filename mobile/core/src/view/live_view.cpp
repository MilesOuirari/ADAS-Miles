#include "miles/live_view.hpp"

#include "camera.hpp"
#include "gl.hpp"
#include "look.hpp"
#include "miles/log.hpp"
#include "neutral.hpp"
#include "scene.hpp"
#include "shaders.hpp"
#include "street.hpp"
#include "street_art.hpp"
#include "street_shaders.hpp"

#include <string>

namespace miles {

using namespace view;

namespace {

/// std140 block `Frame` in shaders.hpp.
struct FrameData {
    M4 view_proj;
    V4 eye, ray_x, ray_y, ray_z;
    V4 sky_top, sky_low, ground, road, pool;
    V4 light_dir, light, ambient_up, ambient_down, box;
    V4 path, left_edge, right_edge, edge_reach;
    V4 field_row, field_col, street;
    V4 pavement, kerb, apron, green, building, building_edge, tree, barrier, post, plate;
};
static_assert(sizeof(FrameData) == 64 + 31 * 16, "FrameData must match the block in the shaders");

V4 with(V3 v, float w) { return {v.x, v.y, v.z, w}; }

enum DecalKind { BAKED_SHADOW, VAGUE_SHADOW, LIGHT, BAND, RING, CROSSING, BAR };

/// The models of the file, then those without front and rear.
constexpr int kBodyCount = kModelCount + kNeutralCount;
constexpr int bodyOf(ModelId id) { return static_cast<int>(id); }
constexpr int bodyOf(NeutralId id) { return kModelCount + static_cast<int>(id); }

/// Everything needed to draw one model.
struct Item {
    int     body = bodyOf(ModelId::OWN);
    int     lod = 0;
    float   distance = 0;
    M4      bones[kMaxBones];
    int     bone_count = 1;
    V4      paint, tint, lamps;
};

} // namespace

struct LiveView::Impl {
    explicit Impl(AssetLoader a) : assets(std::move(a)) {}

    AssetLoader assets;
    ModelFile   models;
    Model       neutral[kNeutralCount];
    bool        models_ok = false;
    bool        ready = false;

    struct ModelProgram {
        Program program;
        GLint   bones = -1, paint = -1, tint = -1, lamps = -1, mirror = -1;
    };
    ModelProgram model, depth;
    Program      ground, line, path, decal, glow, copy;
    GLint        line_color = -1, path_color = -1;
    Buffer       frame_buffer;
    VertexArray  empty;
    Texture      shadows;
    Mesh         meshes[kBodyCount][2];
    Stream       strips, decals, glows;
    SmoothTarget smooth;

    Scene     scene;
    Street    street;
    StreetArt art;
    Camera    camera;
    Look   look = nightLook();
    float  day = 0;                       // 0 night .. 1 day
    bool   first = true;
    float  nose = 0, lean = 0, steer = 0; // small movements of the own body

    std::vector<Item>  items;
    std::vector<float> strip_data, decal_data, glow_data;
    struct Span { GLint first; GLsizei count; V4 color; };
    std::vector<Span>  line_spans, edge_spans;
    Span               path_span{};
    size_t             under = 0;         // decals that lie below the lines ...
    size_t             marks = 0;         // ... and the first of those above them

    // ─── Setup ─────────────────────────────────────────────────────────
    bool init() {
        if (ready) return true;
        if (!models_ok) {
            std::vector<uint8_t> data;
            models_ok = assets && assets("view/models.bin", data) && readModels(data, models);
            if (!models_ok) { logError("view/models.bin is missing or damaged"); return false; }
            for (int i = 0; i < kNeutralCount; ++i) neutral[i] = neutralModel(static_cast<NeutralId>(i));
        }
        using namespace glsl;
        const std::string head = kFrame, color = head + kColor;
        const bool built =
            ground.build("ground", head + kFullVs, color + kField + kGroundFs) &&
            model.program.build("model", head + kModelVs, color + kModelFs) &&
            depth.program.build("model depth", head + kModelVs, kNothingFs) &&
            line.build("line", head + kStripVs, head + kLineFs) &&
            path.build("path", head + kStripVs, head + kPathFs) &&
            decal.build("decal", head + kDecalVs, head + kDecalFs) &&
            glow.build("glow", head + kGlowVs, kGlowFs) &&
            copy.build("copy", head + kFullVs, kCopyFs) &&
            art.build(head, color);
        if (!built) return false;
        for (ModelProgram* p : {&model, &depth}) {
            p->bones  = p->program.at("u_bones");
            p->mirror = p->program.at("u_mirror");
            p->paint  = p->program.at("u_paint");
            p->tint   = p->program.at("u_tint");
            p->lamps  = p->program.at("u_lamps");
        }
        line_color = line.at("u_color");
        path_color = path.at("u_color");
        decal.use();
        glUniform1i(decal.at("u_shadow"), 0);
        copy.use();
        glUniform1i(copy.at("u_picture"), 0);
        ground.use();
        glUniform1i(ground.at("u_field"), 0);
        glUseProgram(0);

        GLuint n = 0;
        glGenBuffers(1, &n);
        frame_buffer.reset(n);
        glBindBuffer(GL_UNIFORM_BUFFER, n);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameData), nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
        glGenVertexArrays(1, &n);
        empty.reset(n);
        for (int m = 0; m < kBodyCount; ++m) for (int l = 0; l < 2; ++l) meshes[m][l].upload(shape(m).lods[l]);
        createShadows();
        strips.create({4, 4}, 0);
        decals.create({4, 4, 4}, 1);
        glows.create({4, 4}, 1);
        art.create();
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        ready = true;
        first = true;
        return true;
    }

    const Model& shape(int body) const { return body < kModelCount ? models.models[body] : neutral[body - kModelCount]; }

    void createShadows() {
        GLuint n = 0;
        glGenTextures(1, &n);
        shadows.reset(n);
        glBindTexture(GL_TEXTURE_2D_ARRAY, n);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 6, GL_R8, kShadowWidth, kShadowLength, kBodyCount);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        for (int m = 0; m < kBodyCount; ++m)
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, m, kShadowWidth, kShadowLength, 1, GL_RED, GL_UNSIGNED_BYTE, shape(m).shadow.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    }

    void contextLost() {
        model.program.forget(); depth.program.forget();
        for (Program* p : {&ground, &line, &path, &decal, &glow, &copy}) p->forget();
        frame_buffer.forget();
        empty.forget();
        shadows.forget();
        for (auto& m : meshes) for (Mesh& l : m) l.forget();
        strips.forget(); decals.forget(); glows.forget();
        smooth.forget();
        art.forget();
        ready = false;
    }

    // ─── One model ─────────────────────────────────────────────────────
    /// Turns of hip and knee that keep a cyclist's foot on the pedal, `thigh` and `shin` as built.
    static void pedal(const Bone& crank, float angle, const Bone& thigh, const Bone& shin, float& hip_turn, float& knee_turn) {
        const float arm = thigh.side > 0 ? crank.radius : -crank.radius;
        const V2 hip{thigh.pivot.x, thigh.pivot.y}, knee{shin.pivot.x, shin.pivot.y};
        const V2 centre{crank.pivot.x + kPedalToAnkle.x, crank.pivot.y + kPedalToAnkle.y};
        const V2 built = centre + V2{arm, 0}, ankle = centre + V2{arm * std::cos(angle), arm * std::sin(angle)};
        const auto direction = [](V2 v) { return std::atan2(v.y, v.x); };
        const float upper = length2(knee - hip), lower = length2(built - knee);
        const float d = clamp(length2(ankle - hip), std::fabs(upper - lower) + 1e-3f, upper + lower - 1e-3f);
        const float bend = std::acos(clamp((upper * upper + d * d - lower * lower) / (2.0f * upper * d), -1.0f, 1.0f));
        const float to = direction(ankle - hip) + bend;
        const V2 moved = hip + upper * V2{std::cos(to), std::sin(to)};
        hip_turn  = to - direction(knee - hip);
        knee_turn = direction(ankle - moved) - direction(built - knee) - hip_turn;
    }
    /// Turns the parts of a model. `distance`: way travelled, `steer`: front wheels to the right.
    void pose(Item& item, const M4& place, V3 scale, float distance, float speed, float steering) const {
        const Model& m = shape(item.body);
        item.bone_count = static_cast<int>(m.bones.size());
        const float step = clamp(speed / 1.3f, 0.0f, 1.0f);
        const float phase = 2.0f * kPi * std::fmod(distance / 1.45f, 1.0f);
        const auto thigh_turn = [&](float side) { return step * (0.40f * std::sin(phase + side) + 0.04f); };
        const auto knee_turn  = [&](float side) { return -step * (0.08f + 0.80f * std::max(0.0f, std::cos(phase + side))); };
        float drop = 0;
        if (item.body == bodyOf(ModelId::PERSON)) {     // the lower foot stays on the ground
            drop = 1.0f;
            for (const float side : {0.0f, kPi}) {
                const float a = thigh_turn(side);
                drop = std::min(drop, 0.42f * (1.0f - std::cos(a)) + 0.44f * (1.0f - std::cos(a + knee_turn(side))));
            }
        }
        item.bones[0] = place * scaling(scale) * translation({0, -drop, 0});
        const float crank_angle = -2.0f * kPi * std::fmod(distance / 4.8f, 1.0f);
        const Bone* crank = nullptr;             // set: legs follow the pedals instead of walking
        float knee = 0;
        for (int i = 1; i < item.bone_count; ++i) {
            const Bone& b = m.bones[static_cast<size_t>(i)];
            const float side = b.side > 0 ? 0.0f : kPi;
            float a = 0;
            switch (b.joint) {
                case Joint::WHEEL:
                case Joint::STEERED_WHEEL: {
                    // Wheels stay round when the body is stretched.
                    const float r = b.radius * scale.y;
                    M4 t = place * translation({b.pivot.x * scale.x, r, b.pivot.z * scale.z});
                    if (b.joint == Joint::STEERED_WHEEL) t = t * rotationHeading(steering);
                    item.bones[i] = t * rotationZ(-std::fmod(distance / r, 2.0f * kPi)) * scaling({scale.y, scale.y, scale.z}) * translation(-b.pivot);
                    continue;
                }
                case Joint::THIGH:
                    if (crank && i + 1 < item.bone_count) pedal(*crank, crank_angle, b, m.bones[static_cast<size_t>(i) + 1], a, knee);
                    else a = thigh_turn(side);
                    break;
                case Joint::SHIN:
                    a = crank ? knee : knee_turn(side);
                    break;
                case Joint::ARM:     a = -0.42f * step * std::sin(phase + side); break;
                case Joint::FOREARM: a = step * 0.25f; break;
                case Joint::CRANK:   a = crank_angle; crank = &b; break;
                case Joint::BODY:    break;
            }
            item.bones[i] = item.bones[b.parent] * translation(b.pivot) * rotationZ(a) * translation(-b.pivot);
        }
    }

    void drawItem(const ModelProgram& p, const Item& item, int lod) const {
        float rows[kMaxBones * 12];
        for (int b = 0; b < item.bone_count; ++b)
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) rows[12 * b + 4 * r + c] = item.bones[b].at(r, c);
        glUniform4fv(p.bones, 3 * item.bone_count, rows);
        if (p.paint >= 0) glUniform4fv(p.paint, 1, &item.paint.x);
        if (p.tint >= 0)  glUniform4fv(p.tint, 1, &item.tint.x);
        if (p.lamps >= 0) glUniform4fv(p.lamps, 1, &item.lamps.x);
        meshes[item.body][lod].draw();
    }

    // ─── Collect ───────────────────────────────────────────────────────
    void addDecal(DecalKind kind, float layer, V2 at, float heading, float half_length, float half_width, V3 color, float strength) {
        for (const float v : {at.x, at.y, std::sin(heading), std::cos(heading), half_length, half_width,
                              static_cast<float>(kind), layer, color.x, color.y, color.z, strength}) decal_data.push_back(v);
    }
    void addShadow(int body, V2 at, float heading, V3 scale, float strength) {
        const V3 size = shape(body).size;
        addDecal(BAKED_SHADOW, static_cast<float>(body), at, heading, 0.5f * size.x * scale.x + kShadowMargin,
                 0.5f * size.z * scale.z + kShadowMargin, {0, 0, 0}, strength);
    }
    void addGlow(V3 at, float radius, float stretch, V3 color) {
        for (const float v : {at.x, at.y, at.z, radius, color.x, color.y, color.z, stretch}) glow_data.push_back(v);
    }

    V3 alertColor() const {
        V3 c = look.calm;
        c = mix(c, mix(look.calm, V3{1, 1, 1}, 0.35f), scene.alert[0]);
        c = mix(c, look.caution, scene.alert[1]);
        return mix(c, look.critical, scene.alert[2]);
    }

    void collect(const ViewOptions& o, int detail, float dt) {
        items.clear();
        decal_data.clear();
        glow_data.clear();
        collectStreet(detail);
        under = decal_data.size() / 12;

        // ─── Own car ───────────────────────────────────────────────────
        nose  += (clamp(0.0045f * scene.accel, -0.030f, 0.016f) - nose) * approach(dt, 0.18f);
        lean  += (clamp(0.006f * scene.lateral, -0.025f, 0.025f) - lean) * approach(dt, 0.25f);
        steer += (clamp(std::atan(3.4f * scene.curvature), -0.5f, 0.5f) - steer) * approach(dt, 0.15f);
        const Paint& paint = kPaints[o.paint >= 0 && o.paint < kPaintCount ? o.paint : 0];
        Item own;
        own.paint = with(linear(paint.color), paint.metallic);
        own.tint  = {1, 1, 1, camera.own_car};
        own.lamps = {0.55f * look.lamps, scene.brake, look.lamps, 0};
        const M4 base = translation({kOwnCentre, 0, 0});
        const M4 body = base * translation({0, 0.35f, 0}) * rotationZ(nose) * rotationLean(-lean) * translation({0, -0.35f, 0});
        pose(own, base, {1, 1, 1}, static_cast<float>(std::fmod(scene.travelled, 2.0 * 3.14159265 * 0.360 * 50.0)), 0, steer);
        own.bones[0] = body;
        items.push_back(own);
        addShadow(bodyOf(ModelId::OWN), {kOwnCentre, 0}, 0, {1, 1, 1}, look.shadow * camera.own_car);
        if (scene.brake * camera.own_car > 0.02f) {
            const float k = scene.brake * camera.own_car * (0.45f + 0.55f * look.lamps);
            addDecal(LIGHT, 0, {kOwnCentre - 3.4f, 0}, 0, 2.0f, 1.9f, V3{0.55f, 0.03f, 0.02f}, 0.20f * k);
            for (const float side : {-1.0f, 1.0f}) addGlow(transformPoint(body, {-2.33f, 0.877f, 0.66f * side}), 0.30f, 1.7f, 0.42f * k * V3{1.0f, 0.13f, 0.09f});
        }

        // ─── Road users ────────────────────────────────────────────────
        for (const Actor& a : scene.actors()) addActor(a);
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.distance < b.distance; });

        marks = decal_data.size() / 12;
        for (const Actor& a : scene.actors()) addMark(a);
    }

    /// Marks of the surroundings on the ground, below everything else.
    void collectStreet(int detail) {
        const float calm = 1.0f - 0.7f * street.hush;
        for (const ShownPaint& c : street.paint()) {
            const float shown = c.alpha * c.place.sure * calm * (1.0f - smoothstep(45.0f, 80.0f, length2(c.place.at)));
            if (c.place.crossing) {
                addDecal(CROSSING, 0, c.place.at, c.place.heading, c.place.half_length, c.place.half_width, look.line, 0.62f * shown);
                continue;
            }
            // The lane lines are drawn exactly; what the map knows of them would only make them thick.
            const V2 way{std::cos(c.place.heading), std::sin(c.place.heading)};
            float line_near = 0;
            for (const float t : {-0.7f, 0.0f, 0.7f}) {
                const V2 p = c.place.at + (t * c.place.half_length) * way;
                for (const ShownLine& l : scene.lines())
                    if (p.x < l.line.x_end + 3.0f) line_near = std::max(line_near, l.alpha * (1.0f - smoothstep(0.5f, 0.9f, std::fabs(l.line.at(p.x) - p.y))));
            }
            // A bar across the road is a place to stop, the others are arrows and lines of other lanes.
            const bool across = std::fabs(std::sin(c.place.heading - scene.roadHeading(c.place.at.x))) > 0.7f;
            addDecal(BAR, 0, c.place.at, c.place.heading, c.place.half_length, c.place.half_width, look.line, (across ? 0.75f : look.paint) * shown * (1.0f - (across ? 0.0f : line_near)));
        }
        for (const ShownThing& o : street.things()) {
            const float shown = o.alpha * o.sure * (1.0f - o.hidden) * calm * (1.0f - smoothstep(60.0f, 90.0f, o.pos.x));
            if (shown < 0.02f) continue;
            if (o.kind == ThingKind::TREE) {
                const Crown crown = crownOf(o, camera);
                addDecal(VAGUE_SHADOW, 0, o.pos, 0, 0.55f * crown.width, 0.55f * crown.width, {0, 0, 0}, 0.45f * look.shadow * shown * crown.shown);
            }
            if (o.kind == ThingKind::STREET_LAMP && look.street_lamps > 0.01f && detail > 0) {
                // Weak on purpose: whether it burns is not known, and the road has to stay calm.
                const V2 below = o.pos + V2{0, o.pos.y > 0 ? -1.1f : 1.1f};
                addDecal(LIGHT, 0, below, 0, 6.5f, 6.0f, V3{1.0f, 0.86f, 0.66f}, 0.075f * look.street_lamps * shown);
            }
        }
        for (const LampGlow& g : art.glows()) addGlow(g.at, g.radius, 1.0f, mix(0.6f, 1.0f, look.lamps) * g.color);
    }

    void addActor(const Actor& a) {
        // Lamps, windscreen and wheels would claim a direction. While one body takes the place of the other both are faint.
        const bool person = a.model == ModelId::PERSON, faces = person || a.front >= 0.5f;
        const float change = person ? 1.0f : mix(0.3f, 1.0f, std::fabs(2.0f * a.front - 1.0f));
        Item i;
        i.body = faces ? bodyOf(a.model) : bodyOf(neutralFor(a.model));
        const Model& m = shape(i.body);
        const V3 scale{a.length / m.size.x, a.height / m.size.y, a.width / m.size.z};
        i.distance = std::hypot(a.pos.x - camera.eye.x, a.pos.y - camera.eye.z);
        i.lod = i.distance > 32.0f ? 1 : 0;
        const float far = 1.0f - smoothstep(90.0f, 130.0f, a.pos.x);
        const float strength = a.alpha * far * change;
        // Uncertain ones are paler: half transparent and closer to the colour of the background.
        const float pale = 1.0f - a.certainty;
        const V3 paint = mix(look.traffic, look.lead, std::max(a.lead, a.focus));
        i.paint = with(mix(paint, look.traffic, pale), 0.35f * a.certainty);
        i.tint  = with(look.people, strength * mix(1.0f, 0.42f, pale));
        i.lamps = {0.5f * look.lamps * a.certainty, a.brake, 0.8f * look.lamps * a.certainty, 0.10f * a.lead};
        const M4 place = translation({a.pos.x, 0, a.pos.y}) * rotationHeading(a.heading);
        // The front wheels show the turn: a bend of the way over the distance between the axles.
        const float steering = clamp(std::atan(0.6f * a.length * a.turning / std::max(std::fabs(a.speed), 2.0f)), -0.5f, 0.5f);
        pose(i, place, scale, a.travelled, std::fabs(a.speed), a.speed < 0 ? -steering : steering);
        items.push_back(i);

        addShadow(i.body, a.pos, a.heading, scale, look.shadow * strength * a.certainty);
        if (pale > 0.01f) addDecal(VAGUE_SHADOW, 0, a.pos, a.heading, 0.5f * a.length + 1.0f, 0.5f * a.width + 0.9f, {0, 0, 0}, 0.35f * look.shadow * strength * pale);

        if (a.brake > 0.02f && faces) {
            const float k = a.brake * strength;
            const V2 rear = a.pos - 0.5f * a.length * V2{std::cos(a.heading), std::sin(a.heading)};
            addDecal(LIGHT, 0, rear - 1.0f * V2{std::cos(a.heading), std::sin(a.heading)}, a.heading, 1.8f, 0.5f * a.width + 0.9f, V3{0.60f, 0.03f, 0.02f}, 0.5f * k * (0.4f + 0.6f * look.lamps));
            const bool two = a.model != ModelId::MOTORCYCLE && a.model != ModelId::BICYCLE;
            const float y = (a.model == ModelId::TRUCK ? 0.95f : a.model == ModelId::BUS ? 1.1f : 0.86f) * scale.y;
            for (const float side : {-1.0f, 1.0f}) {
                if (!two && side < 0) continue;
                const V3 at = transformPoint(place, {-0.5f * a.length, y, two ? 0.38f * a.width * side : 0.0f});
                addGlow(at, 0.42f, 1.3f, 0.60f * k * V3{1.0f, 0.13f, 0.09f});
            }
        }
    }

    /// Marks above the lines: distance band behind the lead, ring around a person.
    void addMark(const Actor& a) {
        const float shown = a.alpha * a.certainty * std::max(a.lead, a.focus);
        if (shown < 0.01f) return;
        const V3 color = mix(look.calm, alertColor(), std::max(a.focus, a.lead));
        if (a.cls == ObjClass::PERSON) {
            const float r = 0.95f;
            addDecal(RING, 0, a.pos, 0, r, r, color, shown);
            return;
        }
        // Behind it. Without a front that is the end nearer to us.
        const float half = 1.6f, end = a.front < 0.5f && std::cos(a.heading) < 0 ? -1.0f : 1.0f, sn = end * std::sin(a.heading), cs = end * std::cos(a.heading);
        const float gap = 0.5f * a.length + half + 0.25f;
        addDecal(BAND, 0, {a.pos.x - gap * cs, a.pos.y - gap * sn}, a.heading, half, 0.5f * a.width + 0.45f, color, 0.95f * shown);
    }

    // ─── Strips along the road ─────────────────────────────────────────
    template <class At>
    GLsizei addStrip(float from, float to, float edge, At at, const float (&look_of)[4], float (*opacity)(float, float, float)) {
        const GLsizei before = static_cast<GLsizei>(strip_data.size() / 8);
        // Denser near the camera, where a bend shows its corners.
        const int steps = 48;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float x = from + (to - from) * t * (0.35f + 0.65f * t);
            const float y = at(x), slope = (at(x + 0.25f) - at(x - 0.25f)) / 0.5f;
            const float n = 1.0f / std::sqrt(1.0f + slope * slope);
            for (const float side : {-1.0f, 1.0f}) {
                const float d = side * edge;
                for (const float v : {x - d * slope * n, y + d * n, look_of[0] < 0 ? side : d, x - from * (look_of[0] < 0 ? 1.0f : 0.0f),
                                      std::fabs(look_of[0]), look_of[1], look_of[2] * opacity(x, from, to), look_of[3]}) strip_data.push_back(v);
            }
        }
        return static_cast<GLsizei>(strip_data.size() / 8) - before;
    }

    /// Where the road ends: a continuous line, quieter than the lane lines.
    void addEdge(const ShownEdge& e) {
        const std::vector<EdgeLine::Point>& p = e.line.points;
        if (p.size() < 2) return;
        constexpr int kBetween = 4;
        const auto at = [&p](size_t i, float t) {                  // smooth curve through the points
            const V2 a = p[i ? i - 1 : 0].at, b = p[i].at, c = p[i + 1].at, d = p[std::min(i + 2, p.size() - 1)].at;
            return 0.5f * (2.0f * b + t * (c - a) + (t * t) * (2.0f * a - 5.0f * b + 4.0f * c - d) + (t * t * t) * (3.0f * b - a - 3.0f * c + d));
        };
        const GLint first_vertex = static_cast<GLint>(strip_data.size() / 8);
        float along = 0;
        V2 last = p[0].at;
        for (size_t i = 0; i + 1 < p.size(); ++i) for (int k = i ? 1 : 0; k <= kBetween; ++k) {
            const float t = static_cast<float>(k) / kBetween;
            const V2 q = at(i, t), way = at(i, std::min(t + 0.05f, 1.0f)) - at(i, std::max(t - 0.05f, 0.0f));
            const float n = std::max(length2(way), 1e-4f);
            const V2 beside{-way.y / n, way.x / n};
            along += length2(q - last);
            last = q;
            // A lane line close by already says it.
            float line_near = 0;
            for (const ShownLine& l : scene.lines())
                if (q.x < l.line.x_end) line_near = std::max(line_near, l.alpha * (1.0f - smoothstep(0.25f, 0.55f, std::fabs(l.line.at(q.x) - q.y))));
            const float weight = mix(e.line.weight(i), e.line.weight(i + 1), t);
            const float shown = weight * weight * (1.0f - line_near) * (1.0f - smoothstep(50.0f, 85.0f, q.x)) * smoothstep(-13.0f, -7.0f, q.x);
            for (const float side : {-1.0f, 1.0f}) {
                const V2 v = q + (0.5f * side) * beside;
                for (const float f : {v.x, v.y, 0.5f * side, along, 0.055f, 0.0f, shown, 0.0f}) strip_data.push_back(f);
            }
        }
        const float strength = e.kind == EdgeKind::GREEN || e.kind == EdgeKind::PARKED ? 0.8f : 1.0f;
        edge_spans.push_back({first_vertex, static_cast<GLsizei>(strip_data.size() / 8) - first_vertex, with(strength * look.road_edge, 0)});
    }

    void collectStrips() {
        strip_data.clear();
        line_spans.clear();
        edge_spans.clear();
        for (int side = 0; side < 2; ++side) addEdge(street.edge(side));
        for (const ShownLine& l : scene.lines()) {
            const float half = 0.070f, reach = l.line.x_end;
            // Beyond the last seen point nothing is drawn; behind the car the line continues where it was driven past.
            const auto at = [&l](float x) {
                const float x0 = clamp(l.line.x_begin, 0.0f, 20.0f);
                if (x >= x0) return l.line.at(x);
                const float slope = l.line.c1 + x0 * (2 * l.line.c2 + 3 * x0 * l.line.c3);
                return l.line.at(x0) + (x - x0) * slope;
            };
            const float look_of[4] = {half, l.dash, l.alpha * mix(0.55f, 1.0f, l.own), 0};
            const GLint first_vertex = static_cast<GLint>(strip_data.size() / 8);
            const GLsizei n = addStrip(-13.0f, reach, 0.75f, at, look_of, [](float x, float from, float to) {
                return smoothstep(from, from + 7.0f, x) * (1.0f - smoothstep(0.45f * to, to, x));
            });
            line_spans.push_back({first_vertex, n, with(mix(look.line, look.caution, l.warn), look.line_halo * (1.0f + 2.0f * l.warn))});
        }
        path_span = {};
        if (scene.path_alpha > 0.01f && scene.path_length > 1.0f) {
            const float urgent = std::max(scene.alert[1], scene.alert[2]);
            const float look_of[4] = {-1, 0, scene.path_alpha, scene.path_length};
            path_span.first = static_cast<GLint>(strip_data.size() / 8);
            path_span.count = addStrip(kLensToBumper + 0.15f, kLensToBumper + scene.path_length, 0.86f, [this](float x) { return scene.pathAt(x); }, look_of,
                                       [](float, float, float) { return 1.0f; });
            path_span.color = with(alertColor(), urgent);
        }
    }

    // ─── Draw ──────────────────────────────────────────────────────────
    void writeFrame(int detail) {
        FrameData f;
        f.view_proj = camera.view_proj;
        f.eye = with(camera.eye, static_cast<float>(detail));
        f.ray_x = with(camera.ray_x, 0);
        f.ray_y = with(camera.ray_y, 0);
        f.ray_z = with(camera.ray_z, 0);
        f.sky_top = with(look.sky_top, look.exposure);
        f.sky_low = with(look.sky_low, look.haze);
        f.ground = with(look.ground, look.grid);
        f.road = with(look.road, scene.road_alpha);
        f.pool = with(look.pool, look.pool_radius);
        f.light_dir = with(normalize({-0.45f, 1.0f, -0.38f}), 0);
        f.light = with(look.light, 0);
        f.ambient_up = with(look.ambient_up, look.reflect);
        f.ambient_down = with(look.ambient_down, 0);
        f.box = with(look.box, look.box_side);
        f.path = {scene.curvature, static_cast<float>(scene.travelled), look.headlight, static_cast<float>(std::fmod(scene.time, 1000.0))};
        f.left_edge = scene.left_edge;
        f.right_edge = scene.right_edge;
        f.edge_reach = {std::max(scene.road_reach, 1.0f), 0, 0, 0};
        const GroundField& g = street.ground();
        if (!g.empty()) {
            const float cs = std::cos(g.heading()), sn = std::sin(g.heading());
            const float down = 1.0f / (static_cast<float>(g.rows()) * g.cell()), right = 1.0f / (static_cast<float>(g.columns()) * g.cell());
            f.field_row = {cs * down, sn * down, -(cs * g.corner().x + sn * g.corner().y) * down, g.slope()};
            f.field_col = {-sn * right, cs * right, (sn * g.corner().x - cs * g.corner().y) * right, 1};
        }
        f.street = {street.hush, camera.above, look.street_lamps, 0};
        f.pavement = with(look.pavement, 0);
        f.kerb = with(look.kerb, look.gutter);
        f.apron = with(look.apron, 0);
        f.green = with(look.green, 0);
        f.building = with(look.building, look.windows);
        f.building_edge = with(look.building_edge, look.edge);
        f.tree = with(look.tree, 0);
        f.barrier = with(look.barrier, 0);
        f.post = with(look.post, 0);
        f.plate = with(look.plate, look.plate_rim);
        glBindBuffer(GL_UNIFORM_BUFFER, frame_buffer.id());
        glBufferData(GL_UNIFORM_BUFFER, sizeof f, &f, GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, frame_buffer.id());
    }

    void drawModels(bool reflection, int detail) {
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        const float mirror = reflection ? -1.0f : 1.0f;
        glFrontFace(reflection ? GL_CW : GL_CCW);
        for (const ModelProgram* p : {&depth, &model}) { p->program.use(); glUniform1f(p->mirror, mirror); }
        for (Item& item : items) {
            const int lod = reflection ? (detail > 1 ? item.lod : 1) : item.lod;
            const float opacity = item.tint.w;
            if (opacity < 0.01f) continue;
            if (reflection) {
                if (item.distance > 36.0f) continue;
                item.tint.w *= look.mirror;
            }
            const bool solid = item.tint.w > 0.995f;
            if (!solid) {
                // Depth first, so that only the nearest surface shines through and not the inside.
                depth.program.use();
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                glDepthFunc(GL_LESS);
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
                drawItem(depth, item, lod);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glDepthFunc(GL_LEQUAL);
                glDepthMask(GL_FALSE);
                glEnable(GL_BLEND);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
                model.program.use();
            }
            drawItem(model, item, lod);
            if (!solid) { glDepthMask(GL_TRUE); glDepthFunc(GL_LESS); glDisable(GL_BLEND); }
            item.tint.w = opacity;
        }
        glFrontFace(GL_CCW);
        glDisable(GL_CULL_FACE);
    }

    void drawDecals(size_t first_one, size_t count) {
        if (!count) return;
        decals.fill(decal_data.data() + 12 * first_one, 12 * count);
        decal.use();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, shadows.id());
        decals.bind();
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(count));
    }

    void draw(const LiveState* state, const ViewOptions& options, int width, int height, float dt) {
        if (width <= 0 || height <= 0) return;
        GLint window = 0, samples = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &window);
        glViewport(0, 0, width, height);
        dt = std::isfinite(dt) ? clamp(dt, 0.0f, 0.1f) : 0.0f;

        const float to = options.night ? 0.0f : 1.0f;
        day = first ? to : day + clamp(to - day, -dt / 0.5f, dt / 0.5f);
        look = day <= 0 ? nightLook() : day >= 1 ? dayLook() : blend(nightLook(), dayLook(), smoothstep(0, 1, day));
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        if (!ready) {
            const V3 c = look.sky_low;
            glClearColor(std::pow(c.x, 0.4545f), std::pow(c.y, 0.4545f), std::pow(c.z, 0.4545f), 1);
            glClear(GL_COLOR_BUFFER_BIT);
            return;
        }
        if (first) camera.restart();
        first = false;

        const int detail = options.detail < 0 ? 0 : options.detail > 2 ? 2 : options.detail;
        scene.update(state, dt);
        street.update(state, scene, dt);
        camera.update(options, width, height, scene.speed, scene.curvature, kOwnCentre, dt);
        art.prepare(street, scene, camera, detail > 0 && look.street_lamps > 0.5f, detail, dt);
        art.uploadGround(street.ground());
        collect(options, detail, dt);
        collectStrips();
        writeFrame(detail);

        glGetIntegerv(GL_SAMPLES, &samples);
        const bool own_target = samples < 2 && detail > 0 && smooth.begin(width, height);
        glViewport(0, 0, width, height);
        glClearDepthf(1.0f);
        // The colour is covered completely, but clearing spares tile based chips from loading the old picture.
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

        // Everything on the road is painted back to front and needs no depth.
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glBindVertexArray(empty.id());
        ground.use();
        art.bindGround();
        glDrawArrays(GL_TRIANGLES, 0, 3);

        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        drawDecals(0, under);
        glDisable(GL_BLEND);

        if (detail > 0) drawModels(true, detail);

        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        if (!strip_data.empty()) {
            strips.fill(strip_data.data(), strip_data.size());
            strips.bind();
            line.use();
            for (const std::vector<Span>* spans : {&edge_spans, &line_spans}) for (const Span& s : *spans) {
                glUniform4fv(line_color, 1, &s.color.x);
                glDrawArrays(GL_TRIANGLE_STRIP, s.first, s.count);
            }
            if (path_span.count) {
                path.use();
                glUniform4fv(path_color, 1, &path_span.color.x);
                glDrawArrays(GL_TRIANGLE_STRIP, path_span.first, path_span.count);
            }
        }
        drawDecals(under, marks - under);
        drawDecals(marks, decal_data.size() / 12 - marks);
        glDisable(GL_BLEND);
        art.drawVolumes();

        drawModels(false, detail);
        art.drawPosts();

        if (!glow_data.empty()) {
            glEnable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
            glDepthMask(GL_FALSE);
            glows.fill(glow_data.data(), glow_data.size());
            glow.use();
            glows.bind();
            glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(glow_data.size() / 8));
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
        glDisable(GL_DEPTH_TEST);
        if (own_target) smooth.end(static_cast<GLuint>(window), copy, empty);

        glUseProgram(0);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    }
};

LiveView::LiveView(AssetLoader assets) : impl_(std::make_unique<Impl>(std::move(assets))) {}
LiveView::~LiveView() = default;

bool LiveView::init()        { return impl_->init(); }
void LiveView::contextLost() { impl_->contextLost(); }
void LiveView::draw(const LiveState* state, const ViewOptions& options, int width, int height, float dt) {
    impl_->draw(state, options, width, height, dt);
}
int LiveView::paintCount() { return kPaintCount; }

} // namespace miles
