#include "render/WorldRenderer.hpp"

#include "world/Camera.hpp"
#include "world/Fleet.hpp"
#include "world/PathRibbon.hpp"
#include "world/Scenery.hpp"
#include "world/Shaders.hpp"

#include <limits>

namespace adas::render {

using namespace world;

namespace {

constexpr int     kShadowSize   = 2048;
constexpr float32 kShadowRadius = 58.0f;     // [m] half the side of the shadowed square
constexpr float32 kShadowAhead  = 36.0f;     // [m] its centre, ahead of the ego
constexpr float32 kViewBehind   = 60.0f;
constexpr float32 kViewAhead    = 640.0f;
constexpr int     kCells        = 20;        // > (kViewBehind + kViewAhead) / kCellLength + 1
constexpr int     kNoiseSize    = 256;

enum TextureUnit : int { UNIT_SHADOW = 0, UNIT_NOISE = 1, UNIT_ROAD = 2, UNIT_SIGN = 3 };

/// Tiling noise: r = soft clouds, g = finer structure, b = grain.
GLuint createNoise() {
    const auto lattice = [](int x, int y, int period, uint32 salt) {
        const uint32 kx = static_cast<uint32>(((x % period) + period) % period);
        const uint32 ky = static_cast<uint32>(((y % period) + period) % period);
        return static_cast<float32>(hash32(kx * 374761393u + ky * 668265263u + salt * 1274126177u) >> 8) / 16777216.0f;
    };
    const auto value = [&](float32 u, float32 v, int period, uint32 salt) {
        const float32 x = u * static_cast<float32>(period), y = v * static_cast<float32>(period);
        const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
        const auto ease = [](float32 t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
        const float32 fx = ease(x - static_cast<float32>(ix)), fy = ease(y - static_cast<float32>(iy));
        const float32 a = lattice(ix, iy, period, salt),     b = lattice(ix + 1, iy, period, salt);
        const float32 c = lattice(ix, iy + 1, period, salt), d = lattice(ix + 1, iy + 1, period, salt);
        return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
    };
    const auto fbm = [&](float32 u, float32 v, int period, int octaves, uint32 salt) {
        float32 sum = 0.0f, weight = 0.5f, total = 0.0f;
        for (int o = 0; o < octaves; ++o) {
            sum += weight * value(u, v, period << o, salt + static_cast<uint32>(o));
            total += weight;
            weight *= 0.5f;
        }
        return sum / total;
    };
    const auto spread = [](float32 v) { return static_cast<uint8>(std::clamp((v - 0.5f) * 1.7f + 0.5f, 0.0f, 1.0f) * 255.0f); };

    std::vector<uint8> pixels(static_cast<size_t>(kNoiseSize * kNoiseSize) * 4);
    size_t k = 0;
    for (int y = 0; y < kNoiseSize; ++y) {
        for (int x = 0; x < kNoiseSize; ++x) {
            const float32 u = (static_cast<float32>(x) + 0.5f) / kNoiseSize, v = (static_cast<float32>(y) + 0.5f) / kNoiseSize;
            pixels[k++] = spread(fbm(u, v, 4, 5, 1));
            pixels[k++] = spread(fbm(u, v, 14, 4, 20));
            pixels[k++] = spread(0.5f * value(u, v, 128, 40) + 0.5f * lattice(x, y, kNoiseSize, 41));
            pixels[k++] = 255;
        }
    }
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kNoiseSize, kNoiseSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (GLEW_EXT_texture_filter_anisotropic) {
        // The road is seen at grazing angles: without this its grain blurs a few metres ahead.
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 4.0f);
    }
    return id;
}

} // namespace

// ═══════════════════════════════════════════════════════════════════════════

struct WorldRenderer::Impl {
    struct Cell {
        int     index     = std::numeric_limits<int>::min();
        uint32  signature = 0;
        GpuMesh ground, solid;
    };

    ~Impl() {
        glDeleteTextures(1, &noise);
        glDeleteTextures(1, &road_texture);
        glDeleteTextures(1, &shadow_texture);
        glDeleteFramebuffers(1, &shadow_fbo);
        glDeleteBuffers(1, &frame_ubo);
        glDeleteVertexArrays(1, &empty_vao);
    }

    Logger log{ "WorldRenderer" };

    Shader object_shader, scenery_shader, object_depth, scenery_depth;
    Shader ground_shader, plain_shader, sky_shader, decal_shader, path_shader, glow_shader;

    GLint u_junction = -1, u_crossing = -1, u_ramp = -1;   // arrays, which Shader::set does not cover

    GLuint noise = 0, road_texture = 0;
    GLuint shadow_texture = 0, shadow_fbo = 0;
    GLuint frame_ubo = 0, empty_vao = 0;

    Fleet        fleet;
    PathRibbon   path;
    StreamBuffer decal_buffer, glow_buffer;

    RoadFrame                road;
    CameraRig                camera;
    Mood                     mood;
    Layout                   layout;
    std::array<Cell, kCells> cells;
    uint32                   seed      = 0;
    boolean                  has_world = false;

    // Smoothed presentation state.
    float32   ego_pitch    = 0.0f;
    uint32    lead_id      = 0;
    float32   lead_alpha   = 0.0f;
    glm::vec3 lead_color   = accent::kNeutral;
    std::vector<Decal> lead_marker;      ///< Empty or the one bracket behind the followed vehicle

    glm::mat4     view_proj{ 1.0f };
    FrameUniforms uniforms{};

    // ─── Setup ─────────────────────────────────────────────────────────
    bool init() {
        using namespace glsl;
        const auto build = [](Shader& s, const char* name, std::initializer_list<const char*> vs, std::initializer_list<const char*> fs) {
            const std::string v = join(vs), f = join(fs);
            if (!s.build(name, v.c_str(), f.c_str())) return false;
            const GLuint block = glGetUniformBlockIndex(s.id(), "Frame");
            if (block != GL_INVALID_INDEX) glUniformBlockBinding(s.id(), block, 0);
            s.use();
            s.set("u_shadow", static_cast<int>(UNIT_SHADOW));
            s.set("u_noise",  static_cast<int>(UNIT_NOISE));
            s.set("u_road",   static_cast<int>(UNIT_ROAD));
            s.set("u_sign",   static_cast<int>(UNIT_SIGN));
            return true;
        };
        const bool ok =
            build(object_shader,  "object",        { kFrameBlock, kObjectVs },         { kFrameBlock, kDissolve, kLighting, kSolidFs }) &&
            build(scenery_shader, "scenery",       { kFrameBlock, kBend, kSceneryVs }, { kFrameBlock, kLighting, kSolidFs }) &&
            build(object_depth,   "object depth",  { kFrameBlock, kObjectVs },         { kDepthFs }) &&
            build(scenery_depth,  "scenery depth", { kFrameBlock, kBend, kSceneryVs }, { kDepthFs }) &&
            build(ground_shader,  "ground",        { kFrameBlock, kBend, kGroundVs },  { kFrameBlock, kLighting, kGroundFs }) &&
            build(plain_shader,   "plain",         { kFrameBlock, kPlainVs },          { kFrameBlock, kLighting, kPlainFs }) &&
            build(sky_shader,     "sky",           { kFrameBlock, kSkyVs },            { kFrameBlock, kLighting, kSkyFs }) &&
            build(decal_shader,   "decal",         { kFrameBlock, kDecalVs },          { kFrameBlock, kLighting, kDecalFs }) &&
            build(path_shader,    "path",          { kFrameBlock, kBend, kPathVs },    { kFrameBlock, kPathFs }) &&
            build(glow_shader,    "glow",          { kFrameBlock, kLighting, kGlowVs }, { kFrameBlock, kGlowFs });
        glUseProgram(0);
        if (!ok) return false;
        u_junction = glGetUniformLocation(ground_shader.id(), "u_junction");
        u_crossing = glGetUniformLocation(ground_shader.id(), "u_crossing");
        u_ramp     = glGetUniformLocation(ground_shader.id(), "u_ramp");

        noise = createNoise();
        createRoadTexture();
        if (!createShadowMap()) return false;
        glGenVertexArrays(1, &empty_vao);
        glGenBuffers(1, &frame_ubo);
        glBindBuffer(GL_UNIFORM_BUFFER, frame_ubo);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(FrameUniforms), nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);

        decal_buffer.create({ 4, 4, 4 }, 1);
        glow_buffer.create({ 4, 4 }, 1);
        path.init();
        fleet.init(log);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        return true;
    }

    void createRoadTexture() {
        glGenTextures(1, &road_texture);
        glBindTexture(GL_TEXTURE_2D, road_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast<GLsizei>(RoadFrame::kSamples), 1, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    bool createShadowMap() {
        GLint previous = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
        glGenTextures(1, &shadow_texture);
        glBindTexture(GL_TEXTURE_2D, shadow_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowSize, kShadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        glGenFramebuffers(1, &shadow_fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, shadow_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadow_texture, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        const boolean complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
        if (!complete) log.error("Shadow map framebuffer is incomplete");
        return complete;
    }

    // ─── World around the ego ──────────────────────────────────────────
    void updateCells(const RenderFrame& frame) {
        const boolean restart = frame.new_run || !has_world;
        if (restart) {
            layout.clear();
            mood = moodFor(frame.scenario.type);
            seed = hash32(frame.scenario.seed * 2654435761u + static_cast<uint32>(frame.scenario.type));
            for (auto& c : cells) c.index = std::numeric_limits<int>::min();
            has_world = true;
        }
        layout.merge(frame.features, frame.ego.world_y);

        const SceneryGenerator generator(mood, seed, layout);
        const int first = firstCell(frame.ego.world_y), last = lastCell(frame.ego.world_y);
        int budget = restart ? kCells : 2;   // one new cell per second at most, the rest is reserve
        for (int i = first; i <= last && budget > 0; ++i) {
            Cell& c = slot(i);
            const float32 s0 = static_cast<float32>(i) * kCellLength;
            const uint32  signature = layout.signature(s0, s0 + kCellLength);
            if (c.index == i && c.signature == signature) continue;
            const SceneryMesh mesh = generator.build(i);
            c.ground.upload(mesh.ground);
            c.solid.upload(mesh.solid);
            c.index     = i;
            c.signature = signature;
            --budget;
        }
    }

    static int firstCell(float32 ego_s) { return static_cast<int>(std::floor((ego_s - kViewBehind) / kCellLength)); }
    static int lastCell(float32 ego_s)  { return static_cast<int>(std::floor((ego_s + kViewAhead) / kCellLength)); }
    Cell& slot(int index)               { return cells[static_cast<size_t>(((index % kCells) + kCells) % kCells)]; }

    template <typename Draw>
    void forCells(Shader& shader, float32 from, float32 to, Draw draw) {
        const float32 ego_s = road.egoS();
        shader.set("u_far", mood.view_distance);
        for (int i = firstCell(ego_s); i <= lastCell(ego_s); ++i) {
            const Cell&   c   = slot(i);
            const float32 rel = static_cast<float32>(i) * kCellLength - ego_s;
            if (c.index != i || rel + kCellLength < from || rel > to) continue;
            shader.set("u_cell_s", rel);
            draw(c);
        }
    }

    // ─── Per-image uniforms ────────────────────────────────────────────
    glm::vec3 sunDirection() const {
        const float32 a = glm::radians(mood.sun_azimuth), e = glm::radians(mood.sun_elevation);
        return { std::cos(e) * std::sin(a), std::sin(e), -std::cos(e) * std::cos(a) };
    }

    /// Orthographic light camera that moves in whole texels, so shadow edges do not crawl.
    glm::mat4 lightMatrix(const glm::vec3& sun) const {
        const glm::vec3 centre = road.place(road.egoS() + kShadowAhead, 0.0f).pos;
        const glm::vec3 f = -sun;
        const glm::vec3 r = glm::normalize(glm::cross(f, glm::vec3(0, 1, 0)));
        const glm::vec3 u = glm::cross(r, f);
        constexpr float64 texel = 2.0 * static_cast<float64>(kShadowRadius) / kShadowSize;
        const glm::dvec3 origin(road.origin().x, 0.0, road.origin().y);
        const auto snap = [&](const glm::vec3& axis) {
            const float64 base  = glm::dot(origin, glm::dvec3(axis));
            const float64 world = base + static_cast<float64>(glm::dot(centre, axis));
            return static_cast<float32>(std::floor(world / texel) * texel - base);
        };
        constexpr float32 depth = 170.0f;
        const float32 k = 1.0f / kShadowRadius;
        glm::mat4 m(1.0f);
        m[0] = { r.x * k, u.x * k, f.x / depth, 0.0f };
        m[1] = { r.y * k, u.y * k, f.y / depth, 0.0f };
        m[2] = { r.z * k, u.z * k, f.z / depth, 0.0f };
        m[3] = { -snap(r) * k, -snap(u) * k, -glm::dot(centre, f) / depth, 1.0f };
        return m;
    }

    void updateUniforms(const RenderFrame& frame) {
        const glm::mat4 view = camera.viewMatrix(road);
        const glm::vec3 sun  = sunDirection();
        view_proj = camera.projection(frame.width, frame.height) * view;

        FrameUniforms& u = uniforms;
        u.view_proj     = view_proj;
        u.inv_view_proj = glm::inverse(view_proj);
        u.light_vp      = lightMatrix(sun);
        u.camera        = glm::vec4(camera.eye(road), frame.time);
        u.cam_right     = { view[0][0], view[1][0], view[2][0], 0.0f };
        u.cam_up        = { view[0][1], view[1][1], view[2][1], 0.0f };
        const boolean urban = mood.setting == Setting::CITY || mood.setting == Setting::EXPRESSWAY;
        u.sun_dir       = glm::vec4(sun, 2.0f * kShadowRadius / kShadowSize);
        u.sun_color     = glm::vec4(mood.sun, mood.night);
        u.amb_sky       = glm::vec4(mood.ambient_sky, mood.exposure);
        u.amb_ground    = glm::vec4(mood.ambient_ground, mood.fog_density);
        u.zenith        = glm::vec4(mood.zenith, mood.cloud_cover);
        u.horizon       = glm::vec4(mood.horizon, mood.street_lamps);
        u.glow          = glm::vec4(mood.glow, urban ? 1.0f : 0.0f);
        u.cloud         = glm::vec4(mood.cloud, mood.night > 0.3f ? 0.9f * mood.night : 0.0f);
        u.hill          = glm::vec4(mood.hills, 0.0f);
        u.grass_a       = glm::vec4(mood.grass_a, mood.setting == Setting::CITY ? 0.85f : 0.0f);
        u.grass_b       = glm::vec4(mood.grass_b, mood.setting == Setting::MOTORWAY || mood.setting == Setting::COUNTRY ? 1.0f : 0.0f);
        u.road          = road.roadUniform();
        u.plane         = road.planeUniform();
        glBindBuffer(GL_UNIFORM_BUFFER, frame_ubo);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(FrameUniforms), &u);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, frame_ubo);

        glActiveTexture(GL_TEXTURE0 + UNIT_ROAD);
        glBindTexture(GL_TEXTURE_2D, road_texture);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(RoadFrame::kSamples), 1, GL_RGBA, GL_FLOAT, road.texels().data());
        glActiveTexture(GL_TEXTURE0 + UNIT_NOISE);
        glBindTexture(GL_TEXTURE_2D, noise);
    }

    // ─── Live objects ──────────────────────────────────────────────────
    void collect(const RenderFrame& frame) {
        const float32 dt = std::clamp(frame.dt, 0.0f, 0.1f);
        const float32 ego_s = frame.ego.world_y;
        const float32 pitch = std::clamp(0.0032f * frame.ego.accel, -0.028f, 0.014f);
        ego_pitch = frame.new_run ? pitch : ego_pitch + (pitch - ego_pitch) * (1.0f - std::exp(-7.0f * dt));

        fleet.begin(road, mood, layout, camera.eye(road), camera.eyeOnRoad(), frame.time);
        fleet.updatePresence(frame.objects, frame.new_run, dt);
        if (camera.showsEgo()) fleet.addEgo(frame.ego, ego_pitch);
        const float32 nearest = camera.behind() - 25.0f;   // still casts shadows into the image
        for (size_t i = 0; i < std::min(frame.objects.count, kMaxObjects); ++i) {
            const ObjectData& o = frame.objects.objects[i];
            if (o.s - ego_s > nearest) fleet.addTraffic(o);
        }

        const boolean paved = hasPavement(mood.setting);
        const float32 kerb  = paved ? kKerbHeight : 0.0f;
        const RoadFeatures& f = frame.features;
        for (size_t i = 0; i < f.intersection_count; ++i) fleet.addSignals(f.intersections[i], kerb);
        for (size_t i = 0; i < f.crosswalk_count; ++i)    fleet.addCrossingSigns(f.crosswalks[i], kerb);
        for (size_t i = 0; i < f.sign_count; ++i) {
            const float32 edge = paved ? 8.05f : mood.setting == Setting::COUNTRY ? 8.7f : 9.45f;
            fleet.addSpeedSign(f.signs[i], layout.rightEdge(f.signs[i].s, edge), kerb);
        }
        markLead(frame, dt);
        fleet.upload();
    }

    void markLead(const RenderFrame& frame, float32 dt) {
        lead_marker.clear();
        const ObjectData* lead = nullptr;
        for (size_t i = 0; i < std::min(frame.objects.count, kMaxObjects); ++i) {
            if (frame.hud.lead_id != 0 && frame.objects.objects[i].id == frame.hud.lead_id) lead = &frame.objects.objects[i];
        }
        if (frame.new_run || (lead ? lead->id : 0u) != lead_id) lead_alpha = 0.0f;
        lead_id = lead ? lead->id : 0u;
        const glm::vec3 tint = frame.hud.state == AdasState::AEB_ACTIVE  ? accent::kEmergency
                             : frame.hud.state == AdasState::AEB_WARNING ? accent::kCaution : accent::kNeutral;
        lead_color += (tint - lead_color) * (frame.new_run ? 1.0f : 1.0f - std::exp(-12.0f * dt));
        if (!lead) return;
        lead_alpha += (1.0f - lead_alpha) * (1.0f - std::exp(-6.0f * dt));

        const float32 half_l = 1.7f, half_w = 0.5f * lead->width + 0.85f;
        const float32 back   = 0.5f * lead->length - half_l + 1.25f;
        const RoadFrame::Pose p = road.place(lead->s, lead->d);
        const float32 h = p.heading + lead->yaw, sn = std::sin(h), cs = std::cos(h);
        lead_marker.push_back({ { p.pos.x - back * sn, p.pos.z + back * cs, sn, cs },
                                { half_l, half_w, static_cast<float32>(Decal::LEAD_BRACKET), 0.03f },
                                glm::vec4(lead_color, 0.95f * lead_alpha) });
    }

    // ─── Passes ────────────────────────────────────────────────────────
    void drawShadows() {
        glViewport(0, 0, kShadowSize, kShadowSize);
        glBindFramebuffer(GL_FRAMEBUFFER, shadow_fbo);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.6f, 3.0f);
        object_depth.use();
        object_depth.set("u_clip", uniforms.light_vp);
        fleet.draw(false);
        scenery_depth.use();
        scenery_depth.set("u_clip", uniforms.light_vp);
        forCells(scenery_depth, -60.0f, kShadowAhead + 1.6f * kShadowRadius, [](const Cell& c) { c.solid.draw(); });
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    void setGroundFeatures() {
        const float32 ego_s = road.egoS();
        std::array<glm::vec2, 8> junctions{}, crossings{};
        std::array<glm::vec2, 4> ramps{};
        int nj = 0, nc = 0, nr = 0;
        for (const float32 s : layout.junctions) if (nj < 8) junctions[static_cast<size_t>(nj++)] = { s - ego_s, 0.0f };
        for (const float32 s : layout.crossings) if (nc < 8) crossings[static_cast<size_t>(nc++)] = { s - ego_s, 0.0f };
        for (const auto& r : layout.ramps)       if (nr < 4) ramps[static_cast<size_t>(nr++)] = { r.start_s - ego_s, r.end_s - ego_s };
        glUniform2fv(u_junction, static_cast<GLsizei>(junctions.size()), glm::value_ptr(junctions[0]));
        glUniform2fv(u_crossing, static_cast<GLsizei>(crossings.size()), glm::value_ptr(crossings[0]));
        glUniform2fv(u_ramp, static_cast<GLsizei>(ramps.size()), glm::value_ptr(ramps[0]));
        ground_shader.set("u_junctions", nj);
        ground_shader.set("u_crossings", nc);
        ground_shader.set("u_ramps", nr);
        const boolean paved = hasPavement(mood.setting);
        const boolean fast  = !paved;
        ground_shader.set("u_dash", glm::vec4(fast ? 6.0f : 3.0f, fast ? 18.0f : 9.0f, fast ? 0.16f : 0.13f, paved ? 1.0f : 0.0f));
    }

    void drawWorld() {
        glActiveTexture(GL_TEXTURE0 + UNIT_SHADOW);
        glBindTexture(GL_TEXTURE_2D, shadow_texture);

        object_shader.use();
        object_shader.set("u_clip", view_proj);
        fleet.draw(true);

        const float32 from = camera.behind() - 6.0f;
        scenery_shader.use();
        scenery_shader.set("u_clip", view_proj);
        forCells(scenery_shader, from, kViewAhead, [](const Cell& c) { c.solid.draw(); });

        ground_shader.use();
        setGroundFeatures();
        forCells(ground_shader, from, kViewAhead, [](const Cell& c) { c.ground.draw(); });

        glBindVertexArray(empty_vao);
        plain_shader.use();
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDepthFunc(GL_LEQUAL);
        sky_shader.use();
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDepthFunc(GL_LESS);
    }

    void drawDecals(const std::vector<Decal>& decals) {
        if (decals.empty()) return;
        decal_shader.use();
        decal_buffer.fill(decals);
        decal_buffer.bind();
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(decals.size()));
    }

    void drawOverlays() {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);

        // Light must not brighten a shadow that lies over it, so shadows go first.
        std::sort(fleet.decals.begin(), fleet.decals.end(), [](const Decal& a, const Decal& b) { return a.shape.z < b.shape.z; });
        drawDecals(fleet.decals);
        path_shader.use();
        path_shader.set("u_height", 0.025f);
        path.draw(path_shader);
        drawDecals(lead_marker);

        if (!fleet.glows.empty()) {
            glBlendFunc(GL_ONE, GL_ONE);
            glow_buffer.fill(fleet.glows);
            glow_shader.use();
            glow_buffer.bind();
            glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(fleet.glows.size()));
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    void render(const RenderFrame& frame) {
        GLint target = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);

        road.update(frame.road, frame.ego.world_y, frame.ego.lane_x);
        updateCells(frame);
        camera.update(frame);
        path.update(frame);
        collect(frame);
        updateUniforms(frame);

        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        drawShadows();

        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(target));
        glViewport(0, 0, frame.width, frame.height);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        drawWorld();
        drawOverlays();

        // ─── Leave nothing behind for the next renderer ────────────────
        glUseProgram(0);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
        for (const int unit : { UNIT_SIGN, UNIT_ROAD, UNIT_NOISE, UNIT_SHADOW }) {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        glBlendFunc(GL_ONE, GL_ZERO);
        glDisable(GL_DEPTH_TEST);
    }
};

// ═══════════════════════════════════════════════════════════════════════════

WorldRenderer::WorldRenderer()  = default;
WorldRenderer::~WorldRenderer() = default;

bool WorldRenderer::init() {
    impl_ = std::make_unique<Impl>();
    return impl_->init();
}

void WorldRenderer::render(const RenderFrame& frame) {
    if (impl_) impl_->render(frame);
}

glm::vec3 WorldRenderer::project(const RenderFrame& frame, float32 s, float32 d, float32 height) const {
    if (!impl_) return { 0.0f, 0.0f, -1.0f };
    const glm::vec4 clip = impl_->view_proj * glm::vec4(impl_->road.place(s, d, height).pos, 1.0f);
    if (clip.w <= 0.05f) return { 0.0f, 0.0f, -1.0f };
    return { (0.5f + 0.5f * clip.x / clip.w) * static_cast<float32>(frame.width),
             (0.5f - 0.5f * clip.y / clip.w) * static_cast<float32>(frame.height),
             clip.w };
}

} // namespace adas::render
