#include "props.hpp"

namespace miles::view {
namespace {

struct Corner { V4 share; V3 metres; };

class Builder {
public:
    PropMesh mesh;

    uint16_t add(Corner c, V3 n, Part part, float open = 1) {
        n = normalize(n);
        mesh.vertices.push_back({{c.share.x, c.share.y, c.share.z, c.share.w}, {c.metres.x, c.metres.y, c.metres.z}, static_cast<float>(part), {n.x, n.y, n.z}, open});
        return static_cast<uint16_t>(mesh.vertices.size() - 1);
    }
    /// Corners counter-clockwise seen from outside.
    void quad(const Corner (&c)[4], V3 n, Part part, const float (&open)[4] = {1, 1, 1, 1}) {
        uint16_t i[4];
        for (size_t k = 0; k < 4; ++k) i[k] = add(c[k], n, part, open[k]);
        for (const size_t k : {0u, 1u, 2u, 0u, 2u, 3u}) mesh.indices.push_back(i[k]);
    }
    /// Box between two corners, each with a share of the size and a part in metres.
    void box(const Corner& lo, const Corner& hi, Part side, Part top, bool bottom = false) {
        const auto at = [&](int x, int y, int z) {
            const Corner &a = x ? hi : lo, &b = y ? hi : lo, &c = z ? hi : lo;
            return Corner{{a.share.x, b.share.y, c.share.z, b.share.w}, {a.metres.x, b.metres.y, c.metres.z}};
        };
        const float foot[4] = {0.45f, 0.45f, 1, 1};              // darker where a wall meets the ground
        quad({at(1, 0, 0), at(0, 0, 0), at(0, 1, 0), at(1, 1, 0)}, {0, 0, -1}, side, foot);
        quad({at(0, 0, 1), at(1, 0, 1), at(1, 1, 1), at(0, 1, 1)}, {0, 0, 1}, side, foot);
        quad({at(1, 0, 1), at(1, 0, 0), at(1, 1, 0), at(1, 1, 1)}, {1, 0, 0}, side, foot);
        quad({at(0, 0, 0), at(0, 0, 1), at(0, 1, 1), at(0, 1, 0)}, {-1, 0, 0}, side, foot);
        quad({at(0, 1, 1), at(1, 1, 1), at(1, 1, 0), at(0, 1, 0)}, {0, 1, 0}, top);
        if (bottom) quad({at(0, 0, 0), at(1, 0, 0), at(1, 0, 1), at(0, 0, 1)}, {0, -1, 0}, side);
    }
    /// Tube from a to b with round shading.
    void tube(const Corner& a, const Corner& b, float ra, float rb, V3 axis, int segments, Part part) {
        axis = normalize(axis);
        const V3 ref = std::fabs(axis.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0}, u = normalize(cross(ref, axis)), v = cross(axis, u);
        std::vector<uint16_t> ring[2];
        for (int k = 0; k <= segments; ++k) {
            const float t = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(segments);
            const V3 d = std::cos(t) * u + std::sin(t) * v;
            ring[0].push_back(add({a.share, a.metres + ra * d}, d, part));
            ring[1].push_back(add({b.share, b.metres + rb * d}, d, part));
        }
        const uint16_t end = add(b, axis, part);
        for (size_t k = 0; k + 1 < ring[0].size(); ++k) {
            for (const uint16_t i : {ring[0][k], ring[0][k + 1], ring[1][k + 1], ring[0][k], ring[1][k + 1], ring[1][k], end, ring[1][k], ring[1][k + 1]}) mesh.indices.push_back(i);
        }
    }
};

const V4 kFoot{0, 0, 0, 0}, kTop{0, 1, 0, 0}, kMiddle{0, 0.5f, 0, 0.5f};

/// Several round tufts grown together: no leaves, no species.
void crown(Builder& b) {
    constexpr int kAround = 16, kUp = 9;
    constexpr float kTall = 1.2f;                      // height of the shape over its width, for the shading
    struct Tuft { V3 at; float radius; };
    static constexpr Tuft tufts[] = {{{0, -0.06f, 0}, 0.40f},        {{0.05f, 0.26f, -0.04f}, 0.29f}, {{0.22f, 0.02f, 0.10f}, 0.28f},
                                     {{-0.14f, 0.05f, 0.21f}, 0.27f}, {{-0.21f, -0.02f, -0.11f}, 0.29f}, {{0.08f, -0.06f, -0.23f}, 0.27f}};
    /// Distance from the middle to the outside in a direction.
    const auto reach = [&](V3 d) {
        float sum = 0;
        for (const Tuft& t : tufts) {
            const float along = dot(t.at, d), inside = t.radius * t.radius - dot(t.at, t.at) + along * along;
            if (inside > 0) sum += std::exp(22.0f * (along + std::sqrt(inside)));
        }
        return std::log(sum) / 22.0f;
    };
    const auto at = [&](float up, float a) {
        const V3 d{std::cos(up) * std::cos(a), std::sin(up), std::cos(up) * std::sin(a)};
        return reach(d) * d;
    };
    const float top = at(0.5f * kPi, 0).y, foot = at(-0.5f * kPi, 0).y;
    std::vector<uint16_t> ring[kUp + 1];
    for (int j = 0; j <= kUp; ++j) for (int i = 0; i <= kAround; ++i) {
        const float up = kPi * (static_cast<float>(j) / kUp - 0.5f), a = 2.0f * kPi * static_cast<float>(i % kAround) / kAround;
        const V3 p = at(up, a), along = at(up, a + 0.03f) - at(up, a - 0.03f), rise = at(up + 0.03f, a) - at(up - 0.03f, a);
        const bool pole = j == 0 || j == kUp;
        const V3 n = pole ? V3{0, p.y, 0} : cross(V3{rise.x, kTall * rise.y, rise.z}, along);
        const float t = clamp((p.y - foot) / (top - foot), 0.0f, 1.0f);
        ring[j].push_back(b.add({{p.x, t, p.z, 1.0f - t}, {}}, n, Part::CROWN, 0.35f + 0.65f * t));
    }
    for (int j = 0; j < kUp; ++j) for (size_t i = 0; i < kAround; ++i)
        for (const uint16_t k : {ring[j][i], ring[j + 1][i], ring[j + 1][i + 1], ring[j][i], ring[j + 1][i + 1], ring[j][i + 1]}) b.mesh.indices.push_back(k);
}

} // namespace

PropMesh propMesh(PropId id) {
    Builder b;
    switch (id) {
        case PropId::BUILDING:
            b.box({{-0.5f, 0, 0, 0}, {}}, {{0.5f, 1, 1, 0}, {}}, Part::WALL, Part::ROOF);
            break;
        case PropId::BARRIER:
            b.box({{-0.5f, 0, 0, 0}, {}}, {{0.5f, 1, 1, 0}, {}}, Part::BARRIER, Part::BARRIER);
            break;
        case PropId::TREE:
            b.tube({kFoot, {}}, {{0, 0.12f, 0, 0.88f}, {}}, 0.17f, 0.10f, {0, 1, 0}, 7, Part::TRUNK);
            crown(b);
            break;
        case PropId::POLE:
            b.tube({kFoot, {}}, {kTop, {}}, 0.075f, 0.055f, {0, 1, 0}, 8, Part::MAST);
            break;
        case PropId::LAMP: {
            b.tube({kFoot, {}}, {kTop, {0, -0.55f, 0}}, 0.085f, 0.055f, {0, 1, 0}, 8, Part::MAST);
            // The arm bends towards the road.
            const V3 bend[] = {{0, -0.55f, 0}, {0.10f, -0.22f, 0}, {0.36f, -0.05f, 0}, {0.80f, 0, 0}};
            for (size_t i = 0; i + 1 < std::size(bend); ++i) b.tube({kTop, bend[i]}, {kTop, bend[i + 1]}, 0.055f, 0.050f, bend[i + 1] - bend[i], 6, Part::MAST);
            b.box({kTop, {0.70f, -0.05f, -0.13f}}, {kTop, {1.42f, 0.05f, 0.13f}}, Part::MAST, Part::MAST);
            b.quad({{kTop, {0.74f, -0.055f, -0.11f}}, {kTop, {1.38f, -0.055f, -0.11f}}, {kTop, {1.38f, -0.055f, 0.11f}}, {kTop, {0.74f, -0.055f, 0.11f}}}, {0, -1, 0}, Part::LUMINAIRE);
            break;
        }
        case PropId::SIGN: {
            b.tube({kFoot, {}}, {{0, 0.9f, 0, 0.1f}, {}}, 0.045f, 0.045f, {0, 1, 0}, 6, Part::MAST);
            // The shader stretches the plate to the measured size.
            for (const float z : {-0.055f, -0.050f}) {
                const float x = z < -0.052f ? 0.5f : -0.5f;
                b.quad({{kMiddle, {x, -0.5f, z}}, {kMiddle, {-x, -0.5f, z}}, {kMiddle, {-x, 0.5f, z}}, {kMiddle, {x, 0.5f, z}}}, {0, 0, x > 0 ? -1.0f : 1.0f}, Part::PLATE);
            }
            break;
        }
        case PropId::LIGHT: {
            const float w = kFaceWidth, h = kFaceHeight;
            b.box({kMiddle, {-0.72f * w, -0.90f * h, -0.02f}}, {kMiddle, {0.72f * w, 0.90f * h, 0.16f}}, Part::HOUSING, Part::HOUSING, true);
            b.quad({{kMiddle, {w, -h, -0.03f}}, {kMiddle, {-w, -h, -0.03f}}, {kMiddle, {-w, h, -0.03f}}, {kMiddle, {w, h, -0.03f}}}, {0, 0, -1}, Part::FACE);
            b.quad({{kMiddle, {-w, -h, -0.025f}}, {kMiddle, {w, -h, -0.025f}}, {kMiddle, {w, h, -0.025f}}, {kMiddle, {-w, h, -0.025f}}}, {0, 0, 1}, Part::HOUSING);
            break;
        }
        case PropId::COUNT: break;
    }
    return std::move(b.mesh);
}

} // namespace miles::view
