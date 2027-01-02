#include "check.hpp"
#include "ground_world.hpp"
#include "offroad/terrain_fit.hpp"
#include <algorithm>

using namespace miles;
using offroad::FittedDepth;
using offroad::fitDepth;

// Depth whose size and zero are not known, and points of SLAM whose distance is: does the whole picture get the right distances?

namespace {

struct Errors { double most = 0, typical = 0; int cells = 0, lost = 0; };

/// Relative errors of the fitted distances between two distances.
Errors compare(const world::Ground& g, const SlamPose& p, const world::Camera& c, const FittedDepth& f, double from, double to) {
    std::vector<double> e;
    Errors out;
    if (f.ahead.empty()) return {9, 9, 0, 0};
    for (int r = 0; r < c.rows; ++r) for (int k = 0; k < c.columns; ++k) {
        const double u = static_cast<double>(c.area.x0) + (k + 0.5) * static_cast<double>(c.area.width()) / c.columns;
        const double v = static_cast<double>(c.area.y0) + (r + 0.5) * static_cast<double>(c.area.height()) / c.rows, t = world::ahead(g, p, c.cam, u, v);
        if (t < from || t >= to) continue;
        const float z = f.ahead[static_cast<size_t>(r * c.columns + k)];
        ++out.cells;
        if (!(z > 0)) { ++out.lost; continue; }
        e.push_back(std::fabs(static_cast<double>(z) / t - 1));
    }
    if (e.empty()) return out;
    std::sort(e.begin(), e.end());
    out.most = e.back();
    out.typical = e[static_cast<size_t>(0.68 * static_cast<double>(e.size()))];
    return out;
}

void testExact() {
    const world::Ground flat;
    const world::Camera c;
    const SlamPose p = world::poseAt(flat, 3, -2, 0.4, 1.4, 0.05, 0.03);
    std::mt19937 rng(1);
    FittedDepth f;
    CHECK(fitDepth(world::look(flat, p, c), world::view(flat, p, c, 60, 0, rng), f));
    NEAR(f.a, 1 / 7.0, 1e-3);
    NEAR(f.b, -0.4 / 7, 2e-3);
    CHECK(f.points == 60 && f.rest < 0.01f);
    const Errors near = compare(flat, p, c, f, 2, 12), far = compare(flat, p, c, f, 12, 25);
    std::printf("exact points, flat: error at most %.1f %% to 12 m, %.1f %% to 25 m; cut out %d of %d and %d of %d\n", 100 * near.most, 100 * far.most, near.lost,
                near.cells, far.lost, far.cells);
    CHECK(near.most < 0.02 && far.most < 0.04);
    CHECK(near.lost == 0 && far.lost < far.cells / 20);        // flat ground is no edge
    int sky = 0;
    for (int k = 0; k < c.columns; ++k) sky += f.ahead[static_cast<size_t>(k)] > 0;                // the first row looks above the horizon
    CHECK(sky == 0);
}

void testNoise() {
    world::Ground hill;
    hill.up = [](double x, double y) { return 0.12 * x + 0.25 * std::sin(0.5 * x) + 0.05 * y; };
    const world::Camera c;
    std::vector<double> near, far;
    int good = 0;
    for (unsigned seed = 1; seed <= 9; ++seed) {
        std::mt19937 rng(seed);
        const SlamPose p = world::poseAt(hill, seed, 0, 0.1 * seed);
        SlamView v = world::view(hill, p, c, 40, 0.05, rng);
        for (size_t i = 0; i < v.points.size(); i += 6) v.points[i].depth *= i % 12 ? 1.8f : 0.6f;             // one in six is wrong and says it is sure
        FittedDepth f;
        if (!fitDepth(world::look(hill, p, c), v, f)) continue;
        ++good;
        near.push_back(compare(hill, p, c, f, 4, 8).typical);
        far.push_back(compare(hill, p, c, f, 8, 25).typical);
    }
    CHECK(good == 9);
    if (near.empty()) return;
    std::sort(near.begin(), near.end());
    std::sort(far.begin(), far.end());
    std::printf("points 5 %% wrong and one in six false: 68 %% within %.1f %% at 4-8 m, %.1f %% at 8-25 m (middle of 9)\n", 100 * near[4], 100 * far[4]);
    CHECK(near[4] < 0.06 && far[4] < 0.11);
}

void testBend() {
    // The network believes that the right half of the picture is 20 % farther away than it is. The points there know better.
    const world::Ground flat;
    const world::Camera c;
    const SlamPose p = world::poseAt(flat, 0, 0, 0);
    std::mt19937 rng(3);
    GroundLook look = world::look(flat, p, c);
    const SlamView v = world::view(flat, p, c, 200, 0.01, rng, 20);
    for (int r = 0; r < c.rows; ++r) for (int k = c.columns / 2; k < c.columns; ++k) {
        float& d = look.depth[static_cast<size_t>(r * c.columns + k)];
        if (d > 0) d = (d - 0.4f) / 1.2f + 0.4f;
    }
    FittedDepth f;
    CHECK(fitDepth(look, v, f));
    const Errors e = compare(flat, p, c, f, 3, 12);
    std::printf("half of the picture wrong by 20 %%: after bending 68 %% within %.1f %%, rest before %.1f %%\n", 100 * e.typical, 100 * static_cast<double>(f.rest));
    CHECK(e.typical < 0.05);
}

void testEdge() {
    // A wall 1.5 m high across the left half, 6 m ahead: between its top and the ground behind it there is nothing in between.
    world::Ground wall;
    wall.up = [](double x, double y) { return x > 6 && x < 6.4 && y < 0 ? 1.0 : 0.0; };
    const world::Camera c;
    const SlamPose p = world::poseAt(wall, 0, 0, 0);
    std::mt19937 rng(4);
    GroundLook look = world::look(wall, p, c);
    FittedDepth f;
    CHECK(fitDepth(look, world::view(wall, p, c, 80, 0.01, rng), f));
    int jumps = 0, kept = 0;
    for (int r = 0; r + 1 < c.rows; ++r) for (int k = 0; k < c.columns / 2 - 2; ++k) {
        const size_t i = static_cast<size_t>(r * c.columns + k), below = i + static_cast<size_t>(c.columns);
        if (!(look.depth[i] > 0) || (look.depth[below] - 0.4f) < 1.5f * (look.depth[i] - 0.4f)) continue;
        ++jumps;
        kept += f.ahead[i] > 0 || f.ahead[below] > 0;
    }
    std::printf("edge of a wall: %d places, %d not cut\n", jumps, kept);
    CHECK(jumps > 50 && kept == 0);
}

void testBonnet() {
    // The own car covers the lower part of the picture. Nothing of it may pull the scale.
    const world::Ground flat;
    const world::Camera c;
    const SlamPose p = world::poseAt(flat, 0, 0, 0);
    std::mt19937 rng(5);
    GroundLook look = world::look(flat, p, c);
    SlamView v = world::view(flat, p, c, 60, 0.02, rng);
    const int top = c.rows * 3 / 4;
    for (size_t i = static_cast<size_t>(top * c.columns); i < look.depth.size(); ++i) look.depth[i] = 7 / 1.3f + 0.4f;
    const float edge = c.area.y0 + 0.75f * c.area.height() - 5;
    v.points.erase(std::remove_if(v.points.begin(), v.points.end(), [&](const SlamPoint& q) { return q.v > edge; }), v.points.end());
    CHECK(v.points.size() > 15);
    FittedDepth f;
    CHECK(fitDepth(look, v, f));
    const Errors e = compare(flat, p, c, f, 8.5, 20);         // the bonnet ends where the ground is 7.8 m away
    std::printf("bonnet over a quarter of the picture: 68 %% within %.1f %%\n", 100 * e.typical);
    CHECK(e.typical < 0.06);
}

void testRefused() {
    const world::Ground flat;
    const world::Camera c;
    const SlamPose p = world::poseAt(flat, 0, 0, 0);
    std::mt19937 rng(6);
    const GroundLook look = world::look(flat, p, c);
    const SlamView good = world::view(flat, p, c, 60, 0.02, rng);
    FittedDepth f;
    SlamView v = good;
    v.points.resize(14);
    CHECK(!fitDepth(look, v, f) && f.points == 14);            // too few
    v = good;
    for (size_t i = 20; i < v.points.size(); ++i) v.points[i].sigma = v.points[i].depth * 0.5f;
    CHECK(fitDepth(look, v, f) && f.points == 20);             // the uncertain ones do not count
    v = good;
    std::uniform_real_distribution<float> any(2, 30);
    for (SlamPoint& q : v.points) q.depth = any(rng);
    CHECK(!fitDepth(look, v, f));                              // points and network contradict each other
    v = good;
    v.lens_height = 0;                                         // not known yet
    CHECK(fitDepth(look, v, f));
    CHECK(compare(flat, p, c, f, 4, 12).typical < 0.05);
    GroundLook bad = look;
    bad.depth.pop_back();
    CHECK(!fitDepth(bad, good, f));
    bad = look;
    bad.area = {};
    CHECK(!fitDepth(bad, good, f));
    bad = look;
    std::fill(bad.depth.begin(), bad.depth.end(), 1.0f);       // says nothing
    CHECK(!fitDepth(bad, good, f));
    for (float& d : bad.depth) d = NAN;
    CHECK(!fitDepth(bad, good, f));
    bad = look;
    for (size_t i = 0; i < bad.depth.size(); i += 7) bad.depth[i] = i % 2 ? NAN : kInf;            // damaged here and there
    fitDepth(bad, good, f);
    bool finite = true;
    for (const float z : f.ahead) finite = finite && std::isfinite(z);
    CHECK(finite);
    CHECK(!fitDepth({}, {}, f));
}

} // namespace

int main() {
    testExact();
    testNoise();
    testBend();
    testEdge();
    testBonnet();
    testRefused();
    return REPORT();
}
