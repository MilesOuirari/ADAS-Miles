#include "street_art.hpp"

#include "scene.hpp"
#include "street_shaders.hpp"

#include <cstddef>

namespace miles::view {
namespace {

const void* offset(size_t n) { return reinterpret_cast<const void*>(n); }

constexpr float kHanging = 4.2f;              ///< Lights above this hang over the road [m]
/// Signs of the map as plates? Of 36 in one drive 4 were traffic signs and 5 were boards; 14 were posts, lamps and trunks, and 13
/// were nothing upright. Until that is better only a post is shown.
constexpr bool  kSignPlates = false;
constexpr float kPost = 0.1f;                 ///< Its width [m]

/// Rectangle on the ground: a wall and what lies behind it, to the right of its direction.
struct Plot { V2 middle, u; float half_u, half_v; };
Plot plotOf(const ShownThing& o) {
    const V2 u{std::cos(o.heading), std::sin(o.heading)}, v{-u.y, u.x};
    return {o.pos + (0.5f * o.depth) * v, u, 0.5f * o.width, 0.5f * o.depth};
}
V2 local(const Plot& p, V2 q) { const V2 d = q - p.middle; return {dot(d, p.u), p.u.x * d.y - p.u.y * d.x}; }

float distanceTo(const Plot& p, V2 q) {
    const V2 d = local(p, q);
    return length2({std::max(std::fabs(d.x) - p.half_u, 0.0f), std::max(std::fabs(d.y) - p.half_v, 0.0f)});
}
/// The straight line from a to b touches the plot.
bool between(const Plot& p, V2 a, V2 b) {
    const V2 q = local(p, a), d = local(p, b) - q;
    float from = 0, to = 1;
    const auto clip = [&](float at, float way, float half) {
        if (std::fabs(way) < 1e-5f) return std::fabs(at) < half;
        const float s = (-half - at) / way, t = (half - at) / way;
        from = std::max(from, std::min(s, t));
        to = std::min(to, std::max(s, t));
        return from < to;
    };
    return clip(q.x, d.x, p.half_u) && clip(q.y, d.y, p.half_v);
}

} // namespace

Crown crownOf(const ShownThing& tree, const Camera& camera) {
    Crown c;
    // A wood is a row of crowns 20 m high. Drawn like that it is a wall up to the edge of the picture, so tall trees
    // are drawn lower than they are; a taller one stays taller.
    constexpr float kTrue = 6.0f, kMore = 4.5f;
    c.height = tree.height <= kTrue ? tree.height : kTrue + kMore * (1.0f - std::exp((kTrue - tree.height) / 9.0f));
    // Near us none leans over our lane, however wide the wood was measured; it becomes smaller as a whole. Further on
    // the lane may bend.
    const float beside = std::min(tree.width, std::max(2.0f * std::fabs(tree.pos.y) - 4.5f, 1.0f));
    c.width = mix(beside, tree.width, smoothstep(12.0f, 30.0f, tree.pos.x));
    c.height = std::min(c.height, 2.5f + 2.0f * c.width);
    // One right beside the eye would hide half of the street.
    const float gap = length2(tree.pos - V2{camera.eye.x, camera.eye.z}) - 0.5f * tree.width;
    c.shown = mix(smoothstep(2.5f, 13.0f, gap), 1.0f, camera.above);
    return c;
}

bool StreetArt::build(const std::string& head, const std::string& color) {
    using namespace glsl;
    if (!volume_.build("volume", head + kPropVs, color + kField + kPropLight + kVolumeFs) ||
        !post_.build("post", head + kPropVs, color + kPropLight + kPostFs)) return false;
    volume_.use();
    glUniform1i(volume_.at("u_field"), 0);
    glUseProgram(0);
    return true;
}

void StreetArt::create() {
    GLuint n = 0;
    glGenBuffers(1, &n);
    instances_.reset(n);
    for (int k = 0; k < kPropCount; ++k) {
        const PropMesh m = propMesh(static_cast<PropId>(k));
        Shape& s = shapes_[k];
        glGenVertexArrays(1, &n);
        s.array.reset(n);
        glGenBuffers(1, &n);
        s.vertices.reset(n);
        glGenBuffers(1, &n);
        s.indices.reset(n);
        s.count = static_cast<GLsizei>(m.indices.size());
        glBindVertexArray(s.array.id());
        glBindBuffer(GL_ARRAY_BUFFER, s.vertices.id());
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m.vertices.size() * sizeof(PropVertex)), m.vertices.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s.indices.id());
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(m.indices.size() * sizeof(uint16_t)), m.indices.data(), GL_STATIC_DRAW);
        constexpr GLsizei stride = sizeof(PropVertex);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, offset(offsetof(PropVertex, share)));
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, offset(offsetof(PropVertex, metres)));
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, offset(offsetof(PropVertex, normal)));
        for (GLuint a = 0; a < 7; ++a) glEnableVertexAttribArray(a);
        for (GLuint a = 3; a < 7; ++a) glVertexAttribDivisor(a, 1);
    }
    glBindVertexArray(0);
    uploaded_ = false;
}

void StreetArt::forget() {
    volume_.forget();
    post_.forget();
    for (Shape& s : shapes_) { s.array.forget(); s.vertices.forget(); s.indices.forget(); s.count = 0; }
    instances_.forget();
    for (int k = 0; k < 2; ++k) { field_[k].forget(); rows_[k] = columns_[k] = 0; }
    uploaded_ = false;
}

void StreetArt::uploadGround(const GroundField& field) {
    if (field.empty() || (uploaded_ && revision_ == field.revision())) return;
    current_ = 1 - current_;
    const int k = current_;
    if (!field_[k] || rows_[k] != field.rows() || columns_[k] != field.columns()) {
        GLuint n = 0;
        glGenTextures(1, &n);
        field_[k].reset(n);
        glBindTexture(GL_TEXTURE_2D, n);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, field.columns(), field.rows());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        rows_[k] = field.rows();
        columns_[k] = field.columns();
    }
    glBindTexture(GL_TEXTURE_2D, field_[k].id());
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, field.columns(), field.rows(), GL_RGBA, GL_UNSIGNED_BYTE, field.shares().data());
    glBindTexture(GL_TEXTURE_2D, 0);
    revision_ = field.revision();
    uploaded_ = true;
}

void StreetArt::bindGround() const {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, field_[current_].id());
}

void StreetArt::add(std::vector<Batch>& to, PropId id, const Instance& i) {
    if (to.empty() || to.back().id != id) to.push_back({id, static_cast<GLsizei>(data_.size()), 0});
    data_.push_back(i);
    ++to.back().count;
}

void StreetArt::prepare(Street& street, const Scene& scene, const Camera& camera, bool night_lamps, int detail, float dt) {
    data_.clear();
    volumes_.clear();
    posts_.clear();
    glows_.clear();
    const V2 eye{camera.eye.x, camera.eye.z};
    std::vector<ShownThing>& things = street.things();

    // What stands behind a building is not visible from here; it fades and does not shine through.
    std::vector<Plot> plots;
    for (const ShownThing& o : things) if (o.kind == ThingKind::BUILDING && o.alpha > 0.4f && o.sure > 0.3f) plots.push_back(plotOf(o));
    // Where we are about to drive there is no wall: one that was measured there is wrong.
    const float reach = clamp(1.5f * scene.speed, 1.0f, 18.0f);
    const auto onOurWay = [&](const ShownThing& o) {
        const Plot p = plotOf(o);
        for (float x = -3; x <= reach; x += 1.5f) if (distanceTo(p, {x, scene.pathAt(x)}) < 0.8f) return true;
        return false;
    };
    for (ShownThing& o : things) {
        bool behind = (o.kind == ThingKind::BUILDING || o.kind == ThingKind::BARRIER) && onOurWay(o);
        if (o.kind == ThingKind::BUILDING) {
            behind = behind || distanceTo(plotOf(o), eye) < 2.5f;      // the eye would be inside
        } else if (o.kind != ThingKind::TRAFFIC_LIGHT && o.kind != ThingKind::BARRIER && camera.above < 0.5f) {
            behind = std::any_of(plots.begin(), plots.end(), [&](const Plot& p) { return between(p, eye, o.pos); });
        }
        // Lights and signs are drawn with their mast; the map knows it as a pole of its own.
        if (o.kind == ThingKind::POLE) behind = behind || std::any_of(things.begin(), things.end(), [&](const ShownThing& c) {
            return ((c.kind == ThingKind::TRAFFIC_LIGHT && c.bottom < kHanging) || c.kind == ThingKind::SIGN) && c.seen && length2(c.pos - o.pos) < 1.2f;
        });
        o.hidden = o.alpha <= 0.05f ? (behind ? 1.0f : 0.0f) : o.hidden + clamp((behind ? 1.0f : 0.0f) - o.hidden, -dt / 0.3f, dt / 0.3f);
    }

    const auto strength = [&](const ShownThing& o) {
        const float room = o.kind == ThingKind::TREE ? crownOf(o, camera).shown : 1.0f;
        // A traffic light that we have passed says nothing to us any more.
        const float passed = o.kind == ThingKind::TRAFFIC_LIGHT ? smoothstep(-2.0f, 1.0f, o.pos.x) : 1.0f;
        return passed * room * o.alpha * (1.0f - o.hidden) * (1.0f - smoothstep(75.0f, 110.0f, o.pos.x)) * smoothstep(-24.0f, -16.0f, o.pos.x);
    };
    struct Order { float distance; const ShownThing* thing; };
    std::vector<Order> volumes, posts;
    for (const ShownThing& o : things) {
        if (strength(o) < 0.01f) continue;
        const bool large = o.kind == ThingKind::BUILDING || o.kind == ThingKind::TREE || o.kind == ThingKind::BARRIER;
        const float d = o.kind == ThingKind::TREE || !large ? length2(o.pos - eye) - 0.5f * (large ? o.width : 0.0f) : distanceTo(plotOf(o), eye);
        (large ? volumes : posts).push_back({d, &o});
    }
    const auto farther = [](const Order& a, const Order& b) { return a.distance > b.distance; };
    std::sort(volumes.begin(), volumes.end(), farther);
    std::sort(posts.begin(), posts.end(), farther);
    const auto nearest_only = [](std::vector<Order>& v, size_t most) { if (v.size() > most) v.erase(v.begin(), v.end() - static_cast<std::ptrdiff_t>(most)); };
    nearest_only(volumes, detail > 0 ? 48 : 20);
    nearest_only(posts, detail > 0 ? 48 : 24);

    // Seen from above the street is a map: everything is low, so that nothing leans over the road.
    const float low = mix(1.0f, 0.12f, camera.above), calm = 1.0f - 0.62f * street.hush;
    const auto instance = [&](const ShownThing& o, float turn, float opacity) {
        const float a = o.heading + turn;
        return Instance{{o.pos.x, o.pos.y, std::cos(a), std::sin(a)}, {o.width, o.height * low, o.depth, o.bottom * low},
                        {strength(o) * opacity, o.sure, 1, 0}, {0, 0, 0, 0}};
    };
    for (const Order& v : volumes) {
        const ShownThing& o = *v.thing;
        if (o.kind == ThingKind::TREE) {
            Instance i = instance(o, o.variety, calm);
            const Crown crown = crownOf(o, camera);
            i.size[0] = i.size[2] = crown.width;
            i.size[1] = low * crown.height;
            add(volumes_, PropId::TREE, i);
        } else {
            add(volumes_, o.kind == ThingKind::BUILDING ? PropId::BUILDING : PropId::BARRIER, instance(o, 0.0f, calm));
        }
    }

    for (const Order& v : posts) {
        const ShownThing& o = *v.thing;
        if (o.kind == ThingKind::POLE) add(posts_, PropId::POLE, instance(o, 0, calm));
        if (o.kind == ThingKind::STREET_LAMP) {
            // The arm reaches over the road, whichever side the lamp stands on.
            Instance i = instance(o, 0, calm);
            const float to_road = o.pos.y > 0 ? -0.5f * kPi : 0.5f * kPi;
            i.place[2] = std::cos(to_road);
            i.place[3] = std::sin(to_road);
            i.look[2] = mix(1.0f, 1.3f, camera.above);
            add(posts_, PropId::LAMP, i);
            if (night_lamps && camera.above < 0.5f) {
                const float s = i.look[0] * o.sure * (1.0f - camera.above);
                glows_.push_back({{o.pos.x + 1.06f * i.place[2], o.height - 0.05f, o.pos.y + 1.06f * i.place[3]}, 0.75f, s * V3{0.20f, 0.165f, 0.115f}});
            }
        }
        if (o.kind == ThingKind::SIGN) {
            Instance i = instance(o, kSignPlates ? 0.5f * kPi : 0.0f, calm);
            if (!kSignPlates) { i.size[0] = i.size[2] = kPost; i.size[3] = 0; }
            add(posts_, kSignPlates ? PropId::SIGN : PropId::POLE, i);
        }
        if (o.kind == ThingKind::TRAFFIC_LIGHT) {
            const float quiet = mix(1.0f - 0.60f * street.hush, 1.0f - 0.25f * street.hush, o.ours);
            Instance i = instance(o, 0.5f * kPi, quiet);           // the face looks along the heading
            // A housing of 30 cm is a dot at 40 m: it is enlarged until it can be read at a glance.
            const float d = std::hypot(length2(o.pos - eye), camera.eye.y - o.height * low);
            const float wanted = mix(0.024f, 0.042f, o.ours) * 2.0f * d * camera.narrow / (2.0f * kFaceWidth);
            const float s = clamp(wanted, mix(0.9f, 1.05f, o.ours), mix(1.9f, 3.0f, o.ours));
            i.look[2] = s;
            i.look[3] = o.ours;
            for (int k = 0; k < 3; ++k) i.lamp[k] = o.lit[k];
            i.lamp[3] = static_cast<float>(o.arrow);
            const float middle = 0.5f * (i.size[1] + i.size[3]);
            // One that hangs over the road shows no mast: where it stands was not seen.
            if (o.bottom < kHanging) {
                Instance mast = i;
                mast.place[0] -= 0.09f * s * i.place[3];               // behind the housing
                mast.place[1] += 0.09f * s * i.place[2];
                mast.size[1] = middle - 0.3f * s;
                mast.size[3] = 0;
                mast.look[2] = 1;
                add(posts_, PropId::POLE, mast);
            }
            add(posts_, PropId::LIGHT, i);

            const float tilt = 1.05f * camera.above, up = std::cos(tilt), back = std::sin(tilt);
            const V2 deeper{-i.place[3], i.place[2]}, to_eye = eye - o.pos;
            // From behind only the housing can be seen; from above the face leans back and is always visible.
            const float front = std::max(smoothstep(0.0f, 0.3f, -dot(deeper, to_eye) / std::max(length2(to_eye), 0.1f)), camera.above);
            static constexpr V3 kColours[] = {{1.0f, 0.10f, 0.06f}, {1.0f, 0.55f, 0.08f}, {0.10f, 0.90f, 0.42f}};
            for (int k = 0; k < 3; ++k) {
                const float on = o.lit[k] * i.look[0] * mix(0.5f, 1.0f, o.sure) * front;
                if (on < 0.02f) continue;
                const float y = 0.365f * s * static_cast<float>(1 - k), z = -0.06f * s;
                const V2 at = o.pos + (y * back + z * up) * deeper;
                glows_.push_back({{at.x, middle + y * up - z * back, at.y}, (0.34f + 0.20f * o.ours) * s, on * mix(0.30f, 0.62f, o.ours) * kColours[k]});
            }
        }
    }
    if (data_.empty()) return;
    glBindBuffer(GL_ARRAY_BUFFER, instances_.id());
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(data_.size() * sizeof(Instance)), data_.data(), GL_STREAM_DRAW);
}

void StreetArt::draw(const Program& program, const std::vector<Batch>& batches) {
    program.use();
    for (const Batch& b : batches) {
        const Shape& s = shapes_[static_cast<size_t>(b.id)];
        glBindVertexArray(s.array.id());
        glBindBuffer(GL_ARRAY_BUFFER, instances_.id());
        for (GLuint k = 0; k < 4; ++k)
            glVertexAttribPointer(3 + k, 4, GL_FLOAT, GL_FALSE, sizeof(Instance), offset(static_cast<size_t>(b.first) * sizeof(Instance) + k * 4 * sizeof(float)));
        glDrawElementsInstanced(GL_TRIANGLES, s.count, GL_UNSIGNED_SHORT, nullptr, b.count);
    }
}

void StreetArt::drawVolumes() {
    if (volumes_.empty()) return;
    bindGround();
    glEnable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    draw(volume_, volumes_);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
}

void StreetArt::drawPosts() {
    if (posts_.empty()) return;
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    draw(post_, posts_);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
}

} // namespace miles::view
