#ifndef ADAS_RENDER_WORLD_FLEET_HPP
#define ADAS_RENDER_WORLD_FLEET_HPP

/**
 * @file Fleet.hpp
 * @brief Everything that moves or changes state: vehicles, people, signals, signs.
 *
 * Collects one instance list per mesh plus the glow sprites and road decals
 * that belong to it. Motion is a pure function of the published state (wheel
 * angle from distance driven, footsteps from distance walked), so nothing can
 * drift apart from the simulation.
 */

#include "CarImport.hpp"
#include "EgoCar.hpp"
#include "Frame.hpp"
#include "Mood.hpp"
#include "Scenery.hpp"
#include "render/RenderFrame.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <map>

namespace adas::render::world {

struct Glow {
    glm::vec4 place;    ///< Scene position, radius
    glm::vec4 color;    ///< Display colour, strength
};

struct Decal {
    enum Kind { CONTACT_SHADOW = 0, HEADLIGHT_POOL = 1, BRAKE_GLOW = 2, LEAD_BRACKET = 3 };
    glm::vec4 place;    ///< Scene x, z, sine and cosine of the heading
    glm::vec4 shape;    ///< Half length, half width, kind, height
    glm::vec4 color;
};

class Fleet {
public:
    std::vector<Glow>  glows;
    std::vector<Decal> decals;

    void init(const Logger& log) {
        const CarImporter importer(log);
        constexpr const char* names[] = { "sedan", "sedan-sports", "hatchback-sports", "suv", "suv-luxury", "van", "taxi", "police" };
        for (size_t i = 0; i < std::size(names); ++i) {
            Model& m = models_[SEDAN + i];
            if (!importer.load(names[i], m)) buildFallbackCar(m);
            m.repaint = i < 6;
        }
        EgoCarBuilder::build(models_[EGO]);
        buildTruck(models_[TRUCK]);
        buildBus(models_[BUS]);
        buildMotorcycle(models_[MOTORCYCLE]);
        buildSignalRig(models_[SIGNAL_RIGHT], 1.0f);
        buildSignalRig(models_[SIGNAL_LEFT], -1.0f);
        buildSpeedSign(models_[SPEED_SIGN]);
        buildCrossingSign(models_[CROSSING_SIGN]);
        models_[WHEEL].mesh.upload(buildWheel());
        models_[LIMB].mesh.upload(buildLimb(0.72f));
        models_[BALL].mesh.upload(buildBall());
        models_[TORSO].mesh.upload(buildTorso());
        instances_.createRaw();

        for (const int value : { 30, 50, 80, 100, 120 }) {
            const GLuint id = loadTexture(assetPath("textures/limit_" + std::to_string(value) + ".png"));
            if (id) sign_faces_.push_back({ value, id });
        }
    }

    ~Fleet() { for (const auto& f : sign_faces_) glDeleteTextures(1, &f.texture); }

    // ─── Per image ─────────────────────────────────────────────────────
    /// `camera` is the scene position, `viewer` the same in road terms (s from the ego, height, d).
    void begin(const RoadFrame& road, const Mood& mood, const Layout& layout, const glm::vec3& camera, const glm::vec3& viewer, float32 time) {
        road_   = &road;
        mood_   = &mood;
        layout_ = &layout;
        camera_ = camera;
        viewer_ = viewer;
        time_   = time;
        for (auto& list : lists_) list.clear();
        signs_.clear();
        glows.clear();
        decals.clear();
    }

    /// Vehicles join the traffic in plain view and fade in. Whoever is there when a run starts is there at once.
    void updatePresence(const ObjectList& objects, boolean new_run, float32 dt) {
        std::map<uint32, float32> now;
        for (size_t i = 0; i < std::min(objects.count, kMaxObjects); ++i) {
            const uint32 id    = objects.objects[i].id;
            const auto   known = presence_.find(id);
            now[id] = new_run ? 1.0f : known == presence_.end() ? 0.0f : std::min(1.0f, known->second + dt / kFadeInTime);
        }
        presence_.swap(now);
    }

    void addTraffic(const ObjectData& o) {
        switch (o.class_id) {
        case ObjectClass::PEDESTRIAN: addPedestrian(o); return;
        case ObjectClass::TRUCK:      addVehicle(TRUCK, o, haulage(o.variant)); return;
        case ObjectClass::BUS:        addVehicle(BUS, o, transit(o.variant)); return;
        case ObjectClass::BIKE:       addVehicle(MOTORCYCLE, o, rider(o.variant)); return;
        case ObjectClass::CAR:        break;
        }
        const uint32 key = hash32(o.variant * 7919u + 17u);
        const size_t pick = key % 100u;
        const ModelId id = pick < 24 ? SEDAN : pick < 38 ? SEDAN_SPORTS : pick < 58 ? HATCHBACK : pick < 74 ? SUV :
                           pick < 86 ? VAN   : pick < 91 ? SUV_LUXURY : pick < 97 ? TAXI : POLICE;
        addVehicle(id, o, carPaint(key >> 8));
    }

    void addEgo(const EgoState& ego, float32 pitch) {
        ObjectData o;
        o.id = 0;
        o.s = ego.world_y;            o.d = ego.lane_x;
        o.length = kEgoLength;        o.width = kEgoWidth;      o.height = kEgoHeight;
        o.yaw = ego.yaw;              o.speed = ego.speed_kph / 3.6f;
        o.lateral_speed = ego.lateral_speed;
        o.braking = ego.braking;      o.indicator = ego.indicator;
        Livery silver;
        silver.paint = lin(0xAFB9C6);
        addVehicle(EGO, o, silver, pitch, true);
    }

    void addSignals(const Intersection& x, float32 kerb) {
        const float32 s = x.stop_line_s + 2.4f;
        const float32 strength = 0.55f + 0.45f * mood_->night;
        for (const float32 side : { -1.0f, 1.0f }) {
            const RoadFrame::Pose p = road_->place(s, side * 8.05f, kerb);
            Instance i = makeInstance(standing(p.pos, p.heading), s - road_->egoS(), side * 8.05f);
            i.lamps1 = { x.state == TrafficLightState::RED ? 1.0f : 0.0f, x.state == TrafficLightState::YELLOW ? 1.0f : 0.0f,
                         x.state == TrafficLightState::GREEN ? 1.0f : 0.0f, 0.0f };
            const Model& m = models_[side > 0.0f ? SIGNAL_RIGHT : SIGNAL_LEFT];
            for (const auto& l : m.lamps) {
                const float32 on = i.lamps1[static_cast<int>(l.slot) - 4];
                if (on > 0.0f) glow(i, l, glm::vec3(-1, 0, 0), strength * on, 3.0f + 2.5f * mood_->night);
            }
            lists_[side > 0.0f ? SIGNAL_RIGHT : SIGNAL_LEFT].push_back(i);
        }
    }

    void addSpeedSign(const SpeedSign& sign, float32 d, float32 base) {
        const auto face = std::find_if(sign_faces_.begin(), sign_faces_.end(), [&](const SignFace& f) { return f.value == sign.value_kph; });
        if (face == sign_faces_.end()) return;
        const RoadFrame::Pose p = road_->place(sign.s, d, base);
        Instance i = makeInstance(standing(p.pos, p.heading), sign.s - road_->egoS(), d);
        i.lamps0.x = sign.value_kph >= 100 ? 1.0f : 0.0f;
        signs_.push_back({ i, face->texture });
    }

    void addCrossingSigns(const Crosswalk& c, float32 base) {
        for (const float32 d : { -8.0f, 8.0f }) {
            const RoadFrame::Pose p = road_->place(c.s - 2.6f, d, base);
            lists_[CROSSING_SIGN].push_back(makeInstance(standing(p.pos, p.heading), c.s - 2.6f - road_->egoS(), d));
        }
    }

    /// Sends all instances to the GPU. Call once, after the last add.
    void upload() {
        packed_.clear();
        for (size_t k = 0; k < MODEL_COUNT; ++k) {
            first_[k] = packed_.size();
            packed_.insert(packed_.end(), lists_[k].begin(), lists_[k].end());
        }
        first_sign_ = packed_.size();
        for (const auto& s : signs_) packed_.push_back(s.instance);
        instances_.fill(packed_);
    }

    /// Texture unit 3 must be selected by the caller's shader as u_sign.
    void draw(boolean with_faces) const {
        for (size_t k = 0; k < MODEL_COUNT; ++k) {
            models_[k].mesh.drawInstanced(instances_.buffer(), first_[k], lists_[k].size());
        }
        if (with_faces) glActiveTexture(GL_TEXTURE3);
        for (size_t k = 0; k < signs_.size(); ++k) {
            if (with_faces) glBindTexture(GL_TEXTURE_2D, signs_[k].texture);
            models_[SPEED_SIGN].mesh.drawInstanced(instances_.buffer(), first_sign_ + k, 1);
        }
    }

private:
    enum ModelId : size_t {
        SEDAN, SEDAN_SPORTS, HATCHBACK, SUV, SUV_LUXURY, VAN, TAXI, POLICE, EGO, TRUCK, BUS, MOTORCYCLE,
        WHEEL, LIMB, BALL, TORSO, SIGNAL_RIGHT, SIGNAL_LEFT, SPEED_SIGN, CROSSING_SIGN, MODEL_COUNT
    };
    struct SignFace     { int value; GLuint texture; };
    struct SignInstance { Instance instance; GLuint texture; };
    struct Livery       { glm::vec3 paint{ 1.0f }; glm::vec3 cloth{ 1.0f }; };

    // ─── Colours, all taken from the car kit's palette ─────────────────
    static Livery carPaint(uint32 key) {
        constexpr uint32 colors[] = { 0xF1F1F6, 0xF1F1F6, 0xE6E8F0, 0x484A56, 0x3A3C46, 0x9AA2C4, 0x868A9E,
                                      0xDD413E, 0xE8604A, 0x4A6FC8, 0x6494DC, 0x36489C, 0x3DA679, 0x5BB7A0, 0xF2A33C, 0xF0D9BA };
        Livery l;
        l.paint = lin(colors[key % std::size(colors)]);
        return l;
    }
    static Livery haulage(uint32 variant) {
        constexpr uint32 cabs[]    = { 0xF1F1F6, 0xDD413E, 0x4A6FC8, 0x484A56, 0x3DA679, 0xF2A33C };
        constexpr uint32 sheets[]  = { 0xE9EAEC, 0x3F63B4, 0xC24A42, 0xDADCE2, 0x3C8F6D, 0xE3A53F, 0x5D6272 };
        const uint32 key = hash32(variant + 101u);
        return { lin(cabs[key % std::size(cabs)]), lin(sheets[(key >> 8) % std::size(sheets)]) };
    }
    static Livery transit(uint32 variant) {
        constexpr uint32 bodies[] = { 0xF0C04A, 0xDD5A4A, 0xEFF0F4, 0x5BB7A0 };
        constexpr uint32 skirts[] = { 0x484A56, 0xEFF0F4, 0x3F63B4, 0xEFF0F4 };
        const size_t k = hash32(variant + 211u) % std::size(bodies);
        return { lin(bodies[k]), lin(skirts[k]) };
    }
    static Livery rider(uint32 variant) {
        constexpr uint32 bikes[]   = { 0xDD413E, 0x4A6FC8, 0xF2A33C, 0xE6E8F0, 0x3DA679 };
        constexpr uint32 jackets[] = { 0x3A3C46, 0x6E4B3A, 0xB8433C, 0x56607A, 0xC9A24A };
        const uint32 key = hash32(variant + 307u);
        return { lin(bikes[key % std::size(bikes)]), lin(jackets[(key >> 8) % std::size(jackets)]) };
    }

    // ─── Vehicles ──────────────────────────────────────────────────────
    void addVehicle(ModelId id, const ObjectData& o, const Livery& livery, float32 pitch = 0.0f, boolean is_ego = false) {
        const Model&  model = models_[id];
        const float32 rel_s = o.s - road_->egoS();
        const float32 night = mood_->night;
        const RoadFrame::Pose pose = road_->place(o.s, o.d);
        const glm::mat4 frame = standing(pose.pos, pose.heading + o.yaw);
        const glm::vec3 scale(o.length / model.size.x, o.height / model.size.y, o.width / model.size.z);

        glm::mat4 body = frame;
        if (id == MOTORCYCLE) body = glm::rotate(body, std::clamp(0.14f * o.lateral_speed, -0.3f, 0.3f), glm::vec3(1, 0, 0));
        if (pitch != 0.0f) {
            body = glm::translate(body, { 0.0f, 0.35f, 0.0f });
            body = glm::rotate(body, pitch, glm::vec3(0, 0, 1));
            body = glm::translate(body, { 0.0f, -0.35f, 0.0f });
        }
        const float32 visible = is_ego ? 1.0f : visibility(o, rel_s);
        Instance i = makeInstance(glm::scale(body, scale), rel_s, o.d);
        i.view.x = visible;
        const glm::vec3 paint = model.repaint ? livery.paint : model.paint;
        i.paint = glm::vec4(paint, i.paint.w);
        i.cloth = glm::vec4(livery.cloth, i.cloth.w);

        // ─── Lamps ─────────────────────────────────────────────────────
        const float32 flash = std::fmod(time_ * 1.5f + 0.37f * static_cast<float32>(o.id % 8u), 1.0f) < 0.52f ? 1.0f : 0.0f;
        const float32 lit = night > 0.3f ? 1.0f : 0.0f;
        i.lamps0 = { lit > 0.0f ? 1.0f : 0.30f, o.braking ? 1.0f : 0.30f * lit,
                     o.indicator < 0 ? flash : 0.0f, o.indicator > 0 ? flash : 0.0f };
        i.lamps1.w = lit;
        lists_[id].push_back(i);

        for (const auto& l : model.lamps) {
            const float32 on = i.lamps0[static_cast<int>(l.slot)];
            float32 strength = 0.0f;
            switch (l.slot) {
            case LampSlot::HEAD: strength = lit * 0.75f; break;
            case LampSlot::TAIL: strength = o.braking ? 0.50f + 0.30f * night : 0.26f * lit; break;
            default:             strength = on * (0.45f + 0.25f * night); break;
            }
            strength *= visible;
            if (strength > 0.0f) glow(i, l, glm::vec3(l.pos.x > 0.0f ? 1.0f : -1.0f, 0, 0), strength, l.slot == LampSlot::HEAD ? 4.5f : 3.2f);
        }

        // ─── Wheels ────────────────────────────────────────────────────
        const float32 along = std::abs(o.yaw) < 0.8f ? o.s : (o.yaw > 0.0f ? o.d : -o.d);
        const float32 steer = std::clamp(1.5f * o.yaw * (std::abs(o.yaw) < 0.8f ? 1.0f : 0.0f)
                                         + 0.6f * o.length * sampleCurvature(o.s), -0.45f, 0.45f);
        for (const auto& w : model.wheels) {
            if (rel_s > kWheelRange) break;
            const float32 r = w.radius * scale.y;
            glm::mat4 m = glm::translate(id == MOTORCYCLE ? body : frame, { w.pos.x * scale.x, r, w.pos.z * scale.z });
            if (w.steers) m = glm::rotate(m, -steer, glm::vec3(0, 1, 0));
            m = glm::rotate(m, -std::fmod(along / r, 2.0f * kPi), glm::vec3(0, 0, 1));
            Instance wheel = makeInstance(glm::scale(m, glm::vec3(r, r, w.width)), rel_s, o.d);
            wheel.view.x = visible;
            lists_[WHEEL].push_back(wheel);
        }

        // ─── Marks on the road ─────────────────────────────────────────
        const float32 heading = pose.heading + o.yaw;
        const auto on_road = [&](float32 ahead, float32 half_l, float32 half_w, Decal::Kind kind, float32 y, const glm::vec4& c) {
            const float32 sn = std::sin(heading), cs = std::cos(heading);
            decals.push_back({ { pose.pos.x + ahead * sn, pose.pos.z - ahead * cs, sn, cs },
                               { half_l, half_w, static_cast<float32>(kind), y }, c });
        };
        const float32 dark = id == MOTORCYCLE ? 0.45f : 0.62f;
        on_road(0.0f, 0.5f * o.length + 0.45f, 0.5f * o.width + 0.45f, Decal::CONTACT_SHADOW, 0.012f, { 0, 0, 0, dark * visible });
        if (lit > 0.0f && !is_ego) {
            on_road(0.5f * o.length + 8.0f, 8.0f, 2.6f, Decal::HEADLIGHT_POOL, 0.016f, glm::vec4(0.30f, 0.28f, 0.23f, 0.0f) * night * visible);
        }
        if (o.braking && night > 0.3f) {
            on_road(-0.5f * o.length - 1.1f, 1.9f, 1.6f, Decal::BRAKE_GLOW, 0.020f, glm::vec4(0.20f, 0.02f, 0.015f, 0.0f) * night * visible);
        }
    }

    /// Fades in what is new and out what is about to leave the object list far ahead.
    float32 visibility(const ObjectData& o, float32 rel_s) const {
        const auto    known = presence_.find(o.id);
        const float32 far   = std::clamp((kObjectRange - rel_s) / kFadeOutLength, 0.0f, 1.0f);
        return clearOfCamera(o, rel_s) * far * (known == presence_.end() ? 1.0f : known->second);
    }

    /// Whoever queues behind the ego would fill the image from inside: dissolves around the camera.
    float32 clearOfCamera(const ObjectData& o, float32 rel_s) const {
        const float32 along  = std::abs(viewer_.x - rel_s) - 0.5f * o.length;
        const float32 across = std::abs(viewer_.z - o.d) - 0.5f * o.width;
        const float32 above  = viewer_.y - o.height - 1.6f;
        const float32 t = std::clamp((std::max({ along, across, above }) - 0.5f) / 1.4f, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    float32 sampleCurvature(float32 s) const {
        return (road_->place(s + 4.0f, 0.0f).heading - road_->place(s - 4.0f, 0.0f).heading) / 8.0f;
    }

    void glow(const Instance& i, const LampMount& l, const glm::vec3& facing, float32 strength, float32 size) {
        const glm::vec4 p(l.pos, 1.0f);
        const glm::vec3 pos(glm::dot(i.row0, p), glm::dot(i.row1, p), glm::dot(i.row2, p));
        const glm::vec3 dir = glm::normalize(glm::vec3(glm::dot(glm::vec3(i.row0), facing), glm::dot(glm::vec3(i.row1), facing), glm::dot(glm::vec3(i.row2), facing)));
        const float32 seen = std::clamp(1.6f * glm::dot(dir, glm::normalize(camera_ - pos)), 0.0f, 1.0f);
        if (seen <= 0.0f) return;
        glm::vec3 c(1.0f, 0.90f, 0.72f);
        switch (l.slot) {
        case LampSlot::TAIL: case LampSlot::SIGNAL_RED:                       c = { 1.0f, 0.16f, 0.10f }; break;
        case LampSlot::INDICATOR_LEFT: case LampSlot::INDICATOR_RIGHT:        c = { 1.0f, 0.55f, 0.10f }; break;
        case LampSlot::SIGNAL_YELLOW:                                         c = { 1.0f, 0.68f, 0.15f }; break;
        case LampSlot::SIGNAL_GREEN:                                          c = { 0.20f, 1.0f, 0.55f }; break;
        default: break;
        }
        glows.push_back({ { pos, l.radius * size }, { c, strength * seen } });
    }

    // ─── People ────────────────────────────────────────────────────────
    void addPedestrian(const ObjectData& o) {
        Random look(hash32(o.variant * 31u + 5u));
        constexpr uint32 tops[]     = { 0xDD413E, 0xE8B23C, 0x36489C, 0x3DA679, 0x6E7A4E, 0xF0E4D0, 0xE8785A, 0x5B6078, 0x8C5AA0 };
        constexpr uint32 trousers[] = { 0x3D4E6E, 0x2E3038, 0xB49A78, 0x6A6E78, 0x4A4038 };
        constexpr uint32 hairs[]    = { 0x2A211C, 0x4E3524, 0x8A5E36, 0xC9A25E, 0x9A9A9C };
        constexpr uint32 skins[]    = { 0xF2C29E, 0xDDA078, 0xA8704C, 0x6E4632 };
        const glm::vec3 top = lin(tops[look.index(9)]), leg = lin(trousers[look.index(5)]);
        const glm::vec3 hair = lin(hairs[look.index(5)]), skin = lin(skins[look.index(4)]);
        const glm::vec3 shoe = look.chance(0.4f) ? lin(0xEDEDEA) : lin(0x2A2826);
        const boolean coat = look.chance(0.35f), pack = look.chance(0.40f), long_hair = look.chance(0.45f);

        const float32 k     = o.height / 1.76f;
        const float32 rel_s = o.s - road_->egoS();
        const float32 step_up = hasPavement(mood_->setting) ? kKerbHeight * layout_->pavement(o.s) *
                                                              std::clamp((std::abs(o.d) - 7.15f) / 0.25f, 0.0f, 1.0f) : 0.0f;
        const RoadFrame::Pose pose = road_->place(o.s, o.d, step_up);
        const glm::mat4 base = glm::scale(standing(pose.pos, pose.heading + o.yaw), glm::vec3(k));

        const float32 pace   = std::hypot(o.speed, o.lateral_speed);
        const float32 walked = o.s * std::cos(o.yaw) + o.d * std::sin(o.yaw);
        const float32 swing  = std::clamp(pace / 1.2f, 0.0f, 1.0f);
        const float32 phase  = 2.0f * kPi * std::fmod(walked / (1.42f * k), 1.0f) + look.range(0.0f, 6.28f);
        const float32 bob    = 0.022f * swing * std::cos(2.0f * phase);

        const auto part = [&](ModelId id, const glm::mat4& m, const glm::vec3& color) {
            Instance i = makeInstance(base * m, rel_s, o.d);
            i.cloth = glm::vec4(color, i.cloth.w);
            lists_[id].push_back(i);
        };
        const auto limb = [&](const glm::vec3& a, const glm::vec3& b, float32 radius, const glm::vec3& color) {
            const glm::vec3 d = b - a;
            const float32   n = glm::length(d);
            const glm::vec3 y = -d / n, z(0, 0, 1), x = glm::normalize(glm::cross(y, z));
            part(LIMB, { glm::vec4(x * radius, 0), glm::vec4(y * n, 0), glm::vec4(glm::cross(x, y) * radius, 0), glm::vec4(a, 1) }, color);
        };
        const auto ball = [&](const glm::vec3& c, const glm::vec3& r, const glm::vec3& color) {
            part(BALL, glm::scale(glm::translate(glm::mat4(1.0f), c), r), color);
        };

        const float32 hip = 0.93f + bob;
        for (const float32 side : { -1.0f, 1.0f }) {
            const float32 p     = phase + (side > 0.0f ? 0.0f : kPi);
            const float32 thigh = 0.46f * swing * std::sin(p) + 0.05f * swing;
            const float32 knee  = swing * (0.12f + 0.85f * std::max(0.0f, std::cos(p)));
            const glm::vec3 h(0.0f, hip, 0.095f * side);
            const glm::vec3 n = h + 0.45f * glm::vec3(std::sin(thigh), -std::cos(thigh), 0.0f);
            const glm::vec3 f = n + 0.42f * glm::vec3(std::sin(thigh - knee), -std::cos(thigh - knee), 0.0f);
            limb(h, n, 0.088f, leg);
            limb(n, f, 0.064f, leg);
            ball(n, glm::vec3(0.066f), leg);
            ball(f + glm::vec3(0.055f, -0.02f, 0.0f), { 0.125f, 0.045f, 0.048f }, shoe);

            const float32 arm = -0.42f * swing * std::sin(p) + 0.04f, bend = 0.18f + 0.30f * swing * std::max(0.0f, -std::sin(p));
            const glm::vec3 s(0.0f, 1.41f + bob, 0.195f * side);
            const glm::vec3 e = s + 0.28f * glm::vec3(std::sin(arm), -std::cos(arm), 0.10f * side);
            const glm::vec3 w = e + 0.24f * glm::vec3(std::sin(arm + bend), -std::cos(arm + bend), 0.0f);
            ball(s, glm::vec3(0.066f), top);
            limb(s, e, 0.058f, top);
            limb(e, w, 0.044f, top);
            ball(w, glm::vec3(0.042f), skin);
        }
        part(TORSO, glm::scale(glm::translate(glm::mat4(1.0f), { 0.0f, hip - 0.04f, 0.0f }), { 0.125f, 0.56f, 0.195f }), top);
        if (coat) part(LIMB, glm::scale(glm::translate(glm::mat4(1.0f), { 0.0f, hip - 0.34f, 0.0f }), { 0.185f, -0.40f, 0.21f }), top);
        if (pack) part(TORSO, glm::scale(glm::translate(glm::mat4(1.0f), { -0.165f, 1.05f + bob, 0.0f }), { 0.085f, 0.36f, 0.135f }), lin(0x4B5670));
        limb({ 0.0f, 1.56f + bob, 0.0f }, { 0.0f, 1.44f + bob, 0.0f }, 0.050f, skin);
        ball({ 0.012f, 1.635f + bob, 0.0f }, { 0.098f, 0.122f, 0.084f }, skin);
        ball({ -0.022f, 1.668f + bob, 0.0f }, { 0.102f, 0.108f, 0.094f }, hair);
        if (long_hair) ball({ -0.055f, 1.575f + bob, 0.0f }, { 0.062f, 0.135f, 0.090f }, hair);

        decals.push_back({ { pose.pos.x, pose.pos.z, std::sin(pose.heading + o.yaw), std::cos(pose.heading + o.yaw) },
                           { 0.55f, 0.50f, static_cast<float32>(Decal::CONTACT_SHADOW), step_up + 0.012f }, { 0, 0, 0, 0.45f } });
    }

    static constexpr float32 kWheelRange    = 150.0f;   ///< Beyond this a wheel covers less than two pixels
    static constexpr float32 kObjectRange   = 258.0f;   ///< Just before the end of the object list [m]
    static constexpr float32 kFadeOutLength = 14.0f;    ///< [m]
    static constexpr float32 kFadeInTime    = 0.7f;     ///< [s]

    std::array<Model, MODEL_COUNT>                 models_;
    std::array<std::vector<Instance>, MODEL_COUNT> lists_;
    std::array<size_t, MODEL_COUNT>                first_{};
    std::vector<SignInstance> signs_;
    std::vector<SignFace>     sign_faces_;
    std::vector<Instance>     packed_;
    size_t                    first_sign_ = 0;
    StreamBuffer              instances_;
    std::map<uint32, float32> presence_;        ///< Object → 0 just arrived .. 1 fully there

    const RoadFrame* road_ = nullptr;
    const Mood*      mood_ = nullptr;
    const Layout*    layout_ = nullptr;
    glm::vec3        camera_{ 0.0f };
    glm::vec3        viewer_{ 0.0f };
    float32          time_ = 0.0f;
};

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_FLEET_HPP
