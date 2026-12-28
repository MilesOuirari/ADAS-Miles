#include "neutral.hpp"

namespace miles::view {
namespace {

/// Outline at one height: a rectangle with round corners, half length, half width [m].
struct Ring { float y, length, width, round; };
/// Smooth surface through several of them. Between two shells there is an edge.
struct Shell { std::vector<Ring> rings; uint8_t shade; Material material; };

constexpr uint8_t kBody = 255, kCabin = 205, kFoot = 26;          ///< Brightness of the surface, sRGB

const std::vector<Shell>& shellsOf(NeutralId id) {
    static const std::vector<Shell> car{
        {{{0.02f, 1.96f, 0.74f, 0.30f}, {0.24f, 2.00f, 0.78f, 0.30f}}, kFoot, Material::MATTE},
        {{{0.22f, 2.10f, 0.84f, 0.40f}, {0.32f, 2.19f, 0.90f, 0.42f}, {0.52f, 2.20f, 0.92f, 0.44f}, {0.72f, 2.17f, 0.91f, 0.46f},
          {0.84f, 2.08f, 0.87f, 0.48f}, {0.90f, 1.92f, 0.80f, 0.48f}, {0.92f, 1.60f, 0.70f, 0.46f}}, kBody, Material::PAINT},
        {{{0.90f, 1.66f, 0.76f, 0.44f}, {1.08f, 1.42f, 0.71f, 0.42f}, {1.26f, 1.16f, 0.65f, 0.40f}, {1.38f, 0.94f, 0.58f, 0.38f},
          {1.46f, 0.70f, 0.46f, 0.34f}, {1.50f, 0.36f, 0.26f, 0.22f}}, kCabin, Material::PAINT}};
    static const std::vector<Shell> large{
        {{{0.02f, 4.70f, 1.05f, 0.20f}, {0.55f, 4.74f, 1.08f, 0.20f}}, kFoot, Material::MATTE},
        {{{0.50f, 4.90f, 1.20f, 0.22f}, {0.62f, 4.98f, 1.24f, 0.24f}, {1.60f, 5.00f, 1.25f, 0.24f}, {3.10f, 4.98f, 1.24f, 0.24f},
          {3.30f, 4.90f, 1.18f, 0.26f}, {3.40f, 4.60f, 1.00f, 0.26f}}, kBody, Material::PAINT}};
    static const std::vector<Shell> narrow{
        {{{0.02f, 0.86f, 0.05f, 0.05f}, {0.36f, 0.90f, 0.06f, 0.06f}}, kFoot, Material::MATTE},
        {{{0.34f, 0.86f, 0.07f, 0.07f}, {0.50f, 0.88f, 0.11f, 0.10f}, {0.72f, 0.82f, 0.13f, 0.12f}, {0.84f, 0.62f, 0.12f, 0.11f}, {0.88f, 0.40f, 0.08f, 0.07f}}, kBody, Material::PAINT},
        {{{0.80f, 0.17f, 0.17f, 0.15f}, {1.00f, 0.16f, 0.17f, 0.15f}, {1.24f, 0.16f, 0.23f, 0.15f}, {1.34f, 0.14f, 0.22f, 0.14f}, {1.42f, 0.10f, 0.13f, 0.10f}, {1.44f, 0.05f, 0.06f, 0.05f}}, kCabin, Material::PAINT},
        {{{1.42f, 0.05f, 0.05f, 0.05f}, {1.48f, 0.10f, 0.09f, 0.09f}, {1.56f, 0.12f, 0.11f, 0.11f}, {1.64f, 0.10f, 0.09f, 0.09f}, {1.69f, 0.04f, 0.04f, 0.04f}}, kCabin, Material::PAINT}};
    return id == NeutralId::LARGE ? large : id == NeutralId::NARROW ? narrow : car;
}

/// Point `k` of `n` around the outline, starting at the right end. Every quarter gets the same share.
V2 around(const Ring& r, int k, int n) {
    const int quarter = n / 4, q = k / quarter % 4, i = k % quarter;
    const float round = std::min({r.round, r.length, r.width}), a = 0.5f * kPi * (static_cast<float>(i) + 0.5f) / static_cast<float>(quarter);
    const V2 p{r.length - round + round * std::cos(a), r.width - round + round * std::sin(a)};
    // The quarters are turned and mirrored so that the outline runs once around and is the same after a half turn.
    const V2 other{r.length - round + round * std::sin(a), r.width - round + round * std::cos(a)};
    switch (q) {
        case 0:  return p;
        case 1:  return {-other.x, other.y};
        case 2:  return {-p.x, -p.y};
        default: return {other.x, -other.y};
    }
}

uint32_t packed(V3 n) {
    const auto part = [](float v) { return static_cast<uint32_t>(std::lround(clamp(v, -1.0f, 1.0f) * 511.0f)) & 1023u; };
    return part(n.x) | part(n.y) << 10 | part(n.z) << 20;
}

void add(Lod& lod, const Shell& shell, int n) {
    const size_t first = lod.vertices.size(), rows = shell.rings.size();
    const auto at = [&](size_t row, int k) { const V2 p = around(shell.rings[row], (k + n) % n, n); return V3{p.x, shell.rings[row].y, p.y}; };
    for (size_t row = 0; row < rows; ++row) for (int k = 0; k < n; ++k) {
        const V3 p = at(row, k), along = at(row, k + 1) - at(row, k - 1), up = at(std::min(row + 1, rows - 1), k) - at(row > 0 ? row - 1 : 0, k);
        const V3 normal = normalize(cross(up, along));
        const float open = clamp(0.35f + 0.8f * p.y, 0.0f, 1.0f);
        Vertex v{};
        v.pos[0] = static_cast<int16_t>(std::lround(p.x / kPositionUnit));
        v.pos[1] = static_cast<int16_t>(std::lround(p.y / kPositionUnit));
        v.pos[2] = static_cast<int16_t>(std::lround(p.z / kPositionUnit));
        v.material = static_cast<uint8_t>(shell.material);
        v.normal = packed(normal);
        v.color[0] = v.color[1] = v.color[2] = shell.shade;
        v.ao = static_cast<uint8_t>(255.0f * open);
        lod.vertices.push_back(v);
    }
    const auto index = [&](size_t row, int k) { return static_cast<uint16_t>(first + row * static_cast<size_t>(n) + static_cast<size_t>(k % n)); };
    for (size_t row = 0; row + 1 < rows; ++row) for (int k = 0; k < n; ++k)
        for (const uint16_t i : {index(row, k), index(row + 1, k), index(row + 1, k + 1), index(row, k), index(row + 1, k + 1), index(row, k + 1)}) lod.indices.push_back(i);
    // Closed above.
    Vertex top = lod.vertices[index(rows - 1, 0)];
    top.pos[0] = top.pos[2] = 0;
    top.normal = packed({0, 1, 0});
    const uint16_t centre = static_cast<uint16_t>(lod.vertices.size());
    lod.vertices.push_back(top);
    for (int k = 0; k < n; ++k) for (const uint16_t i : {index(rows - 1, k), centre, index(rows - 1, k + 1)}) lod.indices.push_back(i);
}

} // namespace

NeutralId neutralFor(ModelId id) {
    switch (id) {
        case ModelId::TRUCK:
        case ModelId::BUS:        return NeutralId::LARGE;
        case ModelId::MOTORCYCLE:
        case ModelId::BICYCLE:    return NeutralId::NARROW;
        default:                  return NeutralId::CAR;
    }
}

Model neutralModel(NeutralId id) {
    Model m;
    m.bones.resize(1);
    m.size = {};
    for (const Shell& shell : shellsOf(id)) {
        add(m.lods[0], shell, 48);
        add(m.lods[1], shell, 16);
        for (const Ring& r : shell.rings) m.size = {std::max(m.size.x, 2 * r.length), std::max(m.size.y, r.y), std::max(m.size.z, 2 * r.width)};
    }
    // Darkness of the ground: full below the body, soft around it.
    m.shadow.resize(static_cast<size_t>(kShadowWidth * kShadowLength));
    for (int row = 0; row < kShadowLength; ++row) for (int column = 0; column < kShadowWidth; ++column) {
        const auto outside = [](int i, int n, float size) {
            const float at = ((static_cast<float>(i) + 0.5f) / static_cast<float>(n) - 0.5f) * (size + 2 * kShadowMargin);
            return std::max(0.0f, std::fabs(at) - 0.5f * size + 0.25f);
        };
        const float d = std::hypot(outside(row, kShadowLength, m.size.x), outside(column, kShadowWidth, m.size.z));
        m.shadow[static_cast<size_t>(row * kShadowWidth + column)] = static_cast<uint8_t>(215.0f * std::exp(-3.0f * d * d) * (1.0f - smoothstep(1.0f, kShadowMargin, d)));
    }
    return m;
}

} // namespace miles::view
