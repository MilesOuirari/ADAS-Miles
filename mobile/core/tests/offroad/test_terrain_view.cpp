#include "check.hpp"
#include "ground_world.hpp"

using namespace miles;

// The part ahead of the car as a small picture: does everything stand at its place, for every heading?

namespace {

constexpr uint8_t kUnknown = static_cast<uint8_t>(GroundKind::UNKNOWN), kEasy = static_cast<uint8_t>(GroundKind::EASY), kSoft = static_cast<uint8_t>(GroundKind::SOFT),
                  kHard = static_cast<uint8_t>(GroundKind::HARD);

TerrainSheet empty(double x, double y) {
    TerrainSheet s;
    s.columns = s.rows = 240;
    s.x = x - 30;
    s.y = y - 30;
    s.cells.resize(240 * 240);
    for (TerrainCell& c : s.cells) c.slope = c.step = c.rough = NAN;
    return s;
}

/// Puts ground of one kind, rising by `steep` along x, into a part of the level axes.
void lay(TerrainSheet& s, double x0, double x1, double y0, double y1, uint8_t kind, uint8_t flags = TerrainCell::SEEN, double steep = 0) {
    for (int r = 0; r < s.rows; ++r) for (int c = 0; c < s.columns; ++c) {
        const double x = s.x + (c + 0.5) * 0.25, y = s.y + (r + 0.5) * 0.25;
        if (x < x0 || x >= x1 || y < y0 || y >= y1) continue;
        TerrainCell& q = s.cells[static_cast<size_t>(r * s.columns + c)];
        q.kind = kind;
        q.sure = kind == kUnknown ? 0 : 200;
        q.flags = flags;
        q.up = static_cast<float>(steep * x);
    }
}

void testPlaces() {
    const world::Ground flat;
    for (const double heading : {0.0, 0.7, 1.5708, 3.0, -2.2}) {
        TerrainSheet s = empty(5, -3);
        lay(s, -100, 100, -100, 100, kEasy);
        // Something hard 10 m ahead and 4 m to the right.
        const double hx = 5 + 10 * std::cos(heading) - 4 * std::sin(heading), hy = -3 + 10 * std::sin(heading) + 4 * std::cos(heading);
        lay(s, hx - 0.8, hx + 0.8, hy - 0.8, hy + 0.8, kHard);
        const SlamPose p = world::poseAt(flat, 5, -3, heading, 1.4, 0.1, 0.1);
        const TerrainView v = terrainAhead(s, p);
        CHECK(v.cell == 0.5f && v.columns == 40 && v.rows == 50 && v.kind.size() == 2000 && v.steep.size() == 2000 && v.hidden.size() == 2000);
        double row = 0, column = 0;
        int n = 0;
        for (int r = 0; r < v.rows; ++r) for (int c = 0; c < v.columns; ++c) if (v.kind[static_cast<size_t>(r * v.columns + c)] == kHard) { row += r; column += c; ++n; }
        CHECK(n >= 6 && n <= 20);
        NEAR((row / n + 0.5) * 0.5, 10, 0.3);
        NEAR((column / n + 0.5 - 20) * 0.5, 4, 0.3);
        CHECK(v.kind[static_cast<size_t>(2 * v.columns + 20)] == kEasy && v.steep[static_cast<size_t>(8 * v.columns + 20)] == 0);
    }
}

void testUnknown() {
    const world::Ground flat;
    TerrainSheet s = empty(0, 0);
    const SlamPose p = world::poseAt(flat, 0, 0, 0);
    const TerrainView v = terrainAhead(s, p);
    bool nothing = true;
    for (size_t i = 0; i < v.kind.size(); ++i) nothing = nothing && v.kind[i] == kUnknown && v.steep[i] == 255 && v.hidden[i] == 0;
    CHECK(nothing);                                // never seen is unknown, not flat and not free
    // A sheet of another piece or size has nothing to do with this pose.
    lay(s, -30, 30, -30, 30, kEasy);
    CHECK(terrainAhead(s, p).kind[820] == kEasy);
    SlamPose other = p;
    other.piece = 1;
    CHECK(terrainAhead(s, other).kind[820] == kUnknown);
    other = p;
    other.resized = 1;
    CHECK(terrainAhead(s, other).kind[820] == kUnknown);
    // Farther than the map reaches, and sizes that make no sense.
    const TerrainView far = terrainAhead(s, p, 50, 20);
    CHECK(far.rows == 100 && far.kind[static_cast<size_t>(99 * far.columns)] == kUnknown);
    CHECK(terrainAhead(s, p, 0, 20).kind.empty() && terrainAhead(s, p, 25, NAN).kind.empty() && terrainAhead(s, p, 1e9f, 20).kind.empty());
    CHECK(terrainAhead(TerrainSheet{}, p).kind[820] == kUnknown);
}

void testSlope() {
    const world::Ground flat;
    TerrainSheet s = empty(0, 0);
    lay(s, -30, 30, -30, 30, kEasy, TerrainCell::SEEN, std::tan(20 * 0.01745329));
    const SlamPose p = world::poseAt(flat, 0, 0, 0);
    const TerrainView v = terrainAhead(s, p);
    const auto steep = [&](const TerrainView& w, double ahead) { return static_cast<int>(w.steep[static_cast<size_t>(static_cast<int>(ahead * 2) * w.columns + 20)]); };
    NEAR(steep(v, 5), 20, 1);
    NEAR(steep(v, 14), 20, 1);
    CHECK(steep(v, 17) == 255 && v.kind[static_cast<size_t>(34 * v.columns + 20)] == kEasy);       // too far for a slope, not for the kind
    // Where the wheels were the height is exact. Cells beside them that are all half a metre too high make no slope.
    lay(s, -30, 30, -1, 1, kEasy, TerrainCell::SEEN | TerrainCell::DRIVEN, 0);
    lay(s, -30, 30, 1, 30, kEasy, TerrainCell::SEEN, 0);
    lay(s, -30, 30, -30, -1, kEasy, TerrainCell::SEEN, 0);
    for (TerrainCell& c : s.cells) if (!(c.flags & TerrainCell::DRIVEN)) c.up += 0.5f;
    const TerrainView w = terrainAhead(s, p);
    for (const double ahead : {3.0, 8.0, 12.0}) CHECK(steep(w, ahead) == 0);
}

void testHiddenAndMixed() {
    const world::Ground flat;
    TerrainSheet s = empty(0, 0);
    lay(s, 0, 30, -10, 10, kEasy);
    lay(s, 6, 7, -10, 10, kUnknown, TerrainCell::HIDDEN);
    lay(s, 10.0, 10.5, -10, 10, kSoft);
    lay(s, 12, 12.25, -10, 10, kSoft);             // half of a cell of the picture
    const TerrainView v = terrainAhead(s, world::poseAt(flat, 0, 0, 0));
    const auto at = [&](double ahead) { return static_cast<size_t>(static_cast<int>(ahead * 2) * v.columns + 20); };
    CHECK(v.hidden[at(6.2)] == 1 && v.hidden[at(6.7)] == 1 && v.kind[at(6.2)] == kUnknown && v.steep[at(6.2)] == 255);
    CHECK(v.hidden[at(5.2)] == 0 && v.hidden[at(7.7)] == 0);
    CHECK(v.kind[at(10.2)] == kSoft);
    CHECK(v.kind[at(12.2)] == kSoft);              // as much of this as of that: the worse one
}

} // namespace

int main() {
    testPlaces();
    testUnknown();
    testSlope();
    testHiddenAndMixed();
    return REPORT();
}
