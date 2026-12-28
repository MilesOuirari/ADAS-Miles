/// Bodies without front and rear: whoever looks at one from either end must see the same, and nothing that belongs to one end only.
#include "../../src/view/neutral.hpp"
#include "check.hpp"
#include <array>
#include <set>

using namespace miles::view;

namespace {

V3 place(const Vertex& v) { return {v.pos[0] * kPositionUnit, v.pos[1] * kPositionUnit, v.pos[2] * kPositionUnit}; }

void sameFromBothEnds(const Model& m) {
    for (const Lod& lod : m.lods) {
        std::set<std::array<int, 3>> points;
        for (const Vertex& v : lod.vertices) points.insert({v.pos[0], v.pos[1], v.pos[2]});
        size_t missing = 0;
        for (const auto& p : points) {
            bool found = false;                                // to the rounding
            for (int dx = -1; dx <= 1; ++dx) for (int dz = -1; dz <= 1; ++dz) found = found || points.count({-p[0] + dx, p[1], -p[2] + dz});
            missing += !found;
        }
        CHECK(points.size() > 50 && missing == 0);
        for (const Vertex& v : lod.vertices)
            if (v.material == static_cast<uint8_t>(Material::GLASS) || v.material == static_cast<uint8_t>(Material::HEAD) || v.material == static_cast<uint8_t>(Material::TAIL)) { CHECK(false); break; }
    }
}

/// Seen from outside every surface is there: the view leaves out the back of a triangle.
void closed(const Model& m) {
    for (const Lod& lod : m.lods) {
        CHECK(!lod.indices.empty() && lod.indices.size() % 3 == 0);
        size_t inward = 0, wrong_light = 0;
        for (size_t i = 0; i + 2 < lod.indices.size(); i += 3) {
            const Vertex& first = lod.vertices[lod.indices[i]];
            const V3 a = place(first), b = place(lod.vertices[lod.indices[i + 1]]), c = place(lod.vertices[lod.indices[i + 2]]);
            const V3 n = cross(b - a, c - a), middle = (1.0f / 3) * (a + b + c);
            if (dot(n, n) < 1e-9f) continue;
            inward += n.y < 0.3f * std::sqrt(dot(n, n)) && n.x * middle.x + n.z * middle.z < 0;
            const auto part = [&](int shift) { return static_cast<float>(static_cast<int32_t>(first.normal >> shift << 22) >> 22) / 511.0f; };
            if (n.y < 0.95f * std::sqrt(dot(n, n))) wrong_light += n.x * part(0) + n.y * part(10) + n.z * part(20) < 0;
        }
        CHECK(inward == 0);
        CHECK(wrong_light == 0);
    }
}

} // namespace

int main() {
    for (int i = 0; i < kNeutralCount; ++i) {
        const Model m = neutralModel(static_cast<NeutralId>(i));
        sameFromBothEnds(m);
        closed(m);
        CHECK(m.bones.size() == 1 && m.lods[1].indices.size() < m.lods[0].indices.size() && m.lods[0].indices.size() / 3 < 4000);
        CHECK(m.size.x > 1.5f && m.size.y > 1.4f && m.size.z > 0.4f && m.size.x > 2 * m.size.z);
        CHECK(m.shadow.size() == static_cast<size_t>(kShadowWidth * kShadowLength));
        const auto shade = [&](int x, int y) { return m.shadow[static_cast<size_t>(y * kShadowWidth + x)]; };
        CHECK(shade(kShadowWidth / 2, kShadowLength / 2) > 180 && shade(0, 0) < 4 && shade(kShadowWidth / 2, 0) < 4);
    }
    CHECK(neutralFor(ModelId::VAN) == NeutralId::CAR && neutralFor(ModelId::BUS) == NeutralId::LARGE && neutralFor(ModelId::BICYCLE) == NeutralId::NARROW);
    return REPORT();
}
