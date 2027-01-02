#include "check.hpp"
#include "ground_world.hpp"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <ctime>
#include <malloc.h>
#include <new>
#include <thread>

using namespace miles;

// Made-up ground: what does the map say about places whose height is known exactly?

namespace {
std::atomic<long> in_use{0}, most_in_use{0};
}
void* operator new(size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    const long now = in_use += static_cast<long>(malloc_usable_size(p));
    for (long m = most_in_use; now > m && !most_in_use.compare_exchange_weak(m, now);) {}
    return p;
}
void operator delete(void* p) noexcept {
    if (p) in_use -= static_cast<long>(malloc_usable_size(p));
    std::free(p);
}
void operator delete(void* p, size_t) noexcept { operator delete(p); }

namespace {

using world::Ground;
constexpr double kDegree = 0.01745329;

struct Errors { double most = 0, typical = 0; int cells = 0, steep_wrong = 0; };

/// Heights of the map against the ground, for seen cells in a part of the level axes.
Errors compare(const Ground& g, const TerrainSheet& s, double x0, double x1, double y0, double y1) {
    std::vector<double> e;
    Errors out;
    for (double x = x0; x < x1; x += 0.25) for (double y = y0; y < y1; y += 0.25) {
        const TerrainCell* c = s.at(x, y);
        if (!c || !(c->flags & TerrainCell::SEEN)) continue;
        const double mx = (std::floor(x / 0.25) + 0.5) * 0.25, my = (std::floor(y / 0.25) + 0.5) * 0.25;
        e.push_back(std::fabs(static_cast<double>(c->up) - g.up(mx, my)));
    }
    out.cells = static_cast<int>(e.size());
    if (e.empty()) return out;
    std::sort(e.begin(), e.end());
    out.most = e.back();
    out.typical = e[static_cast<size_t>(0.68 * static_cast<double>(e.size()))];
    return out;
}

/// Drives from x = 0 along the x axis and looks every metre. `error`: of the points of SLAM, relative.
void drive(const Ground& g, TerrainMap& map, double metres, double error, std::mt19937& rng, const world::Camera& c = {}, double start = 0) {
    for (double x = start; x < start + metres + 1e-6; x += 0.5) {
        const double rise = std::atan((g.up(x + 1.2, 0) - g.up(x - 1.2, 0)) / 2.4);
        SlamPose p = world::poseAt(g, x, 0, 0, 1.4, -rise);
        p.t = x / 2;
        p.way = x;
        p.speed = {2, 0, 0};
        map.drove(p, 1.4f, 0.5f);
        if (std::fmod(x, 1.0) < 0.01) map.add(world::look(g, p, c), world::view(g, p, c, 60, error, rng));
    }
}

void testFlat() {
    const Ground flat;
    TerrainMap map;
    std::mt19937 rng(1);
    CHECK(!map.sheet());
    const SlamPose p = world::poseAt(flat, 0, 0, 0);
    const world::Camera c;
    CHECK(map.add(world::look(flat, p, c), world::view(flat, p, c, 60, 0, rng)));
    const auto s = map.sheet();
    CHECK(s && s->columns == 240 && s->rows == 240 && s->cell == 0.25f && s->version == 1);
    const Errors e = compare(flat, *s, 2, 20, -4, 4);
    std::printf("flat: %d cells, height wrong by at most %.3f m\n", e.cells, e.most);
    CHECK(e.cells > 1000 && e.most < 0.05);
    int seen = 0, unknown = 0, false_hidden = 0;
    double slope = 0, step = 0;
    for (const TerrainCell& q : s->cells) {
        if (q.flags & TerrainCell::HIDDEN) ++false_hidden;
        if (q.flags & TerrainCell::SEEN) {
            ++seen;
            CHECK(q.sigma > 0.02f && q.sigma < 2 && q.looks == 1 && q.kind == static_cast<uint8_t>(GroundKind::EASY));
            if (std::isfinite(q.slope)) { slope = std::max(slope, static_cast<double>(q.slope)); step = std::max(step, static_cast<double>(q.step)); }
        } else {
            ++unknown;
            CHECK(q.kind == static_cast<uint8_t>(GroundKind::UNKNOWN) && std::isinf(q.sigma) && std::isnan(q.slope) && std::isnan(q.step) && q.looks == 0);
        }
    }
    std::printf("flat: %d cells seen, %d unknown, steepest %.3f, largest step %.3f m, %d falsely hidden\n", seen, unknown, slope, step, false_hidden);
    CHECK(slope < 0.05 && step < 0.05 && false_hidden == 0);
    // Behind the car and beside the picture nothing was seen.
    const TerrainCell* back = s->at(-5, 0);
    CHECK(back && back->flags == 0);
    CHECK(s->at(3, 9)->flags == 0);
    CHECK(s->at(100, 0) == nullptr && s->at(-30.1, 0) == nullptr);
}

void testSlopes() {
    // A slope up, one down and one to the side, seen by a phone that leans in its holder.
    struct Case { const char* name; double ahead, aside, pitch, roll; };
    for (const Case& t : {Case{"up 10 degrees", 10, 0, 0, 0}, Case{"up 20 degrees", 20, 0, 0, 0}, Case{"down 12 degrees", -12, 0, 5, 0}, Case{"to the side 10 degrees", 0, 10, 3, 4}}) {
        Ground g;
        const double a = std::tan(t.ahead * kDegree), b = std::tan(t.aside * kDegree);
        g.up = [=](double x, double y) { return (a * x + b * y) * std::min(1.0, std::max(0.0, (x - 2) / 2)); };            // begins 2 to 4 m ahead
        TerrainMap map;
        std::mt19937 rng(2);
        const world::Camera c;
        for (const double x : {0.0, 0.5, 1.0}) {
            const SlamPose p = world::poseAt(g, x, 0, 0, 1.4, t.pitch * kDegree, t.roll * kDegree);
            CHECK(map.add(world::look(g, p, c), world::view(g, p, c, 80, 0.01, rng)));
        }
        const auto s = map.sheet();
        const Errors e = compare(g, *s, 5, 15, -3, 3);
        std::vector<double> slopes;
        for (double x = 6; x < 15; x += 0.25) for (double y = -2; y < 2; y += 0.25)
            if (const TerrainCell* q = s->at(x, y); q && std::isfinite(q->slope)) slopes.push_back(std::atan(static_cast<double>(q->slope)) / kDegree);
        CHECK(slopes.size() > 200);
        if (slopes.empty()) continue;
        std::sort(slopes.begin(), slopes.end());
        const double middle = slopes[slopes.size() / 2], wanted = std::fabs(t.ahead + t.aside);
        std::printf("%s: height 68 %% within %.2f m, slope %.1f degrees\n", t.name, e.typical, middle);
        CHECK(e.typical < 0.2);
        NEAR(middle, wanted, 2.5);
        const TerrainView view = terrainAhead(*s, world::poseAt(g, 1, 0, 0));
        const int row = 16, column = view.columns / 2;         // 8 m ahead
        NEAR(view.steep[static_cast<size_t>(row * view.columns + column)], wanted, 3);
    }
}

void testDitch() {
    // A ditch 1 m wide and 0.7 m deep right across the way. From where the camera stands its bottom cannot be seen.
    int wrong = 0, marked = 0, all = 0, sure = 0;
    for (const double edge : {5.5, 5.8, 6.0, 6.1, 6.5, 7.0}) for (const double high : {1.2, 1.4, 1.7}) for (const double lean : {0.0, 0.08}) {
        Ground g;
        g.up = [=](double x, double) { return x > edge && x < edge + 1 ? -0.7 : 0.0; };
        TerrainMap map;
        std::mt19937 rng(3);
        const world::Camera c;
        const SlamPose p = world::poseAt(g, 0, 0, 0, high, lean);
        SlamView v = world::view(g, p, c, 60, 0.02, rng);
        v.lens_height = static_cast<float>(high);
        CHECK(map.add(world::look(g, p, c), v));
        const auto s = map.sheet();
        for (double y = -2; y < 2; y += 0.25) {
            bool found = false;
            for (double x = edge; x < edge + 1; x += 0.25) {
                const TerrainCell* q = s->at(x + 0.01, y);
                ++all;
                if (q->flags & TerrainCell::HIDDEN) { ++marked; found = true; continue; }
                const bool low = (q->flags & TerrainCell::SEEN) && ((std::isfinite(q->step) && q->step > 0.1f) || q->up < -0.15f);
                found = found || low;
                wrong += (q->flags & TerrainCell::SEEN) && !low && x > edge + 0.2 && x < edge + 0.7;       // flat ground where there is none
            }
            sure += found;
        }
    }
    std::printf("ditch 1 m wide, 5.5 to 7 m ahead: %d of %d cells hidden, in %d of %d lines something is marked, %d cells called flat\n", marked, all, sure, 36 * 16, wrong);
    CHECK(wrong == 0);
    CHECK(sure == 36 * 16);
}

void testCrest() {
    // Behind a crest the ground falls away: hidden, until the car stands on it.
    Ground g;
    g.up = [](double x, double) { return x < 8 ? 0.1 * x : 0.8 - 0.35 * (x - 8); };
    TerrainMap map;
    std::mt19937 rng(4);
    const world::Camera c;
    const SlamPose p = world::poseAt(g, 0, 0, 0);
    map.add(world::look(g, p, c), world::view(g, p, c, 60, 0.01, rng));
    int seen = 0;
    for (double x = 9; x < 14; x += 0.25) for (double y = -2; y < 2; y += 0.25) seen += map.sheet()->at(x, y)->flags & TerrainCell::SEEN;
    CHECK(seen == 0);
}

void testWheels() {
    Ground g;
    g.up = [](double x, double) { return 0.3 * std::sin(x / 3); };
    TerrainMap map;
    std::mt19937 rng(5);
    drive(g, map, 20, 0.05, rng);
    const auto s = map.sheet();
    double worst = 0;
    int driven = 0;
    for (double x = 2; x < 19; x += 0.25) {
        const TerrainCell* q = s->at(x, 0);
        CHECK(q && (q->flags & TerrainCell::DRIVEN) && (q->flags & TerrainCell::SEEN));
        CHECK(q->sigma >= 0.05f && q->sigma < 0.3f && q->rough > 0 && q->rough < 0.3f);
        worst = std::max(worst, std::fabs(static_cast<double>(q->up) - g.up((std::floor(x / 0.25) + 0.5) * 0.25, 0)));
        for (double y = -2; y < 2; y += 0.25) driven += (s->at(x, y)->flags & TerrainCell::DRIVEN) != 0;
    }
    std::printf("driven: height within %.3f m, strip %.1f m wide; map was off by %.2f / %.2f / %.2f m\n", worst, driven / 68.0 * 0.25, static_cast<double>(s->off[0]),
                static_cast<double>(s->off[1]), static_cast<double>(s->off[2]));
    CHECK(worst < 0.08);                           // the car bridges what is shorter than itself
    CHECK(driven / 68.0 * 0.25 > 1.4 && driven / 68.0 * 0.25 < 2.3);
    CHECK(std::isfinite(s->off[0]) && s->off[0] > 0 && s->off[0] < 0.15f);
    CHECK(std::isfinite(s->off[1]) && s->off[1] < 0.3f);
    // A far look does not spoil what the wheels know.
    const float before = s->at(10, 0)->up;
    Ground wrong;
    wrong.up = [](double, double) { return 1.0; };
    const SlamPose p = [&] { SlamPose q = world::poseAt(wrong, 2, 0, 0); q.way = 20; return q; }();
    map.add(world::look(wrong, p, {}), world::view(wrong, p, {}, 60, 0.01, rng));
    NEAR(map.sheet()->at(10, 0)->up, before, 1e-6);
}

/// A phone that looks 8 degrees too far down in its holder: the ground under the car is still below the car, not behind it.
void testLeaningPhone() {
    const Ground flat;
    TerrainMap map;
    std::mt19937 rng(6);
    const double down = 8 * kDegree;
    for (double x = 0; x < 30; x += 0.5) {
        SlamPose p = world::poseAt(flat, x, 0, 0, 1.4, down);
        p.t = x / 4;
        p.way = x;
        p.speed = {static_cast<float>(4 * std::cos(down)), 0, static_cast<float>(-4 * std::sin(down))};
        map.drove(p, 1.4f, 0);
    }
    NEAR(map.sheet()->at(29, 0)->up, 0, 0.02);
    NEAR(map.sheet()->at(15, 0)->up, 0, 0.02);
}

void testRolling() {
    Ground g;
    g.up = [](double x, double) { return 0.05 * x; };
    TerrainMap map;
    std::mt19937 rng(7);
    drive(g, map, 70, 0.02, rng);
    const auto s = map.sheet();
    CHECK(s->at(70, 0) && !s->at(35, 0) && s->at(41, 0));
    NEAR(s->at(60, 0)->up, 3, 0.1);
    const Errors e = compare(g, *s, 72, 90, -3, 3);
    CHECK(e.cells > 200 && e.typical < 0.15);
    int ghosts = 0;                                // what left the map behind must not come back ahead
    for (double x = 97; x < 100; x += 0.25) for (double y = -25; y < 25; y += 0.25) if (const TerrainCell* q = s->at(x, y)) ghosts += q->flags != 0;
    CHECK(ghosts == 0);
    // And back to where it was: forgotten, not remembered wrongly.
    const SlamPose p = [&] { SlamPose q = world::poseAt(g, 0, 0, 3.14159); q.way = 140; return q; }();
    map.add(world::look(g, p, {}), world::view(g, p, {}, 60, 0.01, rng));
    CHECK(map.sheet()->at(5, 0) && map.sheet()->at(5, 0)->flags == 0);
    CHECK(map.sheet()->at(-8, 0)->flags & TerrainCell::SEEN);
}

void testForgets() {
    const Ground flat;
    const world::Camera c;
    std::mt19937 rng(8);
    TerrainMap map;
    SlamPose p = world::poseAt(flat, 0, 0, 0);
    const auto add = [&] { return map.add(world::look(flat, p, c), world::view(flat, p, c, 60, 0.01, rng)); };
    CHECK(add() && map.sheet()->at(8, 0)->looks == 1);
    CHECK(add() && map.sheet()->at(8, 0)->looks == 2);
    p.piece = 1;
    CHECK(add() && map.sheet()->at(8, 0)->looks == 1 && map.sheet()->piece == 1);
    p.resized = 5;
    p = [&] { SlamPose q = world::poseAt(flat, 0, 0, 3.14159); q.piece = 1; q.resized = 5; return q; }();
    CHECK(add() && map.sheet()->at(8, 0)->flags == 0 && map.sheet()->resized == 5 && map.sheet()->at(-8, 0)->looks == 1);
    const auto kept = map.sheet();
    map.clear();
    CHECK(!map.sheet() && kept->at(-8, 0)->looks == 1);        // who still holds a sheet can go on reading
    // Places that SLAM does not know are not entered.
    p.state = SlamState::LOST;
    CHECK(!add() && !map.sheet());
    p.state = SlamState::STARTING;
    CHECK(!add() && !map.sheet());
    p.state = SlamState::COASTING;
    CHECK(add() && map.sheet());
    p.place[0] = NAN;
    CHECK(!add());
    map.drove(p, 1.4f, 0);
    CHECK(!map.add(GroundLook{}, SlamView{}));
}

void testKinds() {
    Ground g;
    g.kind = [](double, double y) { return y > 1 ? GroundKind::SOFT : y < -1 ? GroundKind::PLANTS : GroundKind::EASY; };
    const world::Camera c;
    std::mt19937 rng(9);
    TerrainMap map;
    SlamPose p = world::poseAt(g, 0, 0, 0);
    const auto kind = [&](double x, double y) { return static_cast<int>(map.sheet()->at(x, y)->kind); };
    CHECK(map.add(world::look(g, p, c), world::view(g, p, c, 60, 0.01, rng)));
    CHECK(kind(8, 0) == static_cast<int>(GroundKind::EASY) && kind(8, 2) == static_cast<int>(GroundKind::SOFT) && kind(8, -2) == static_cast<int>(GroundKind::PLANTS));
    const int once = map.sheet()->at(8, 0)->sure;
    // Too few points to give the depth its size: the kind is still entered where the height is known, and only there.
    Ground changed = g;
    changed.kind = [](double, double) { return GroundKind::SLOW; };
    for (int i = 0; i < 6; ++i) CHECK(!map.add(world::look(changed, p, c), world::view(changed, p, c, 10, 0.01, rng)));
    CHECK(kind(8, 0) == static_cast<int>(GroundKind::SLOW) && map.sheet()->at(8, 0)->looks == 1);
    CHECK(kind(3, 9) == static_cast<int>(GroundKind::UNKNOWN));
    for (int i = 0; i < 6; ++i) map.add(world::look(g, p, c), world::view(g, p, c, 60, 0.01, rng));
    CHECK(map.sheet()->at(8, 2)->sure > once / 2);
    // Something hard has no ground height, but the cell says what stands there.
    Ground rock;
    rock.up = [](double x, double y) { return std::hypot(x - 7, y) < 0.6 ? 0.8 : 0.0; };
    rock.kind = [](double x, double y) { return std::hypot(x - 7, y) < 0.65 ? GroundKind::HARD : GroundKind::EASY; };
    TerrainMap second;
    second.add(world::look(rock, p, c), world::view(rock, p, c, 60, 0.01, rng));
    int hard = 0;
    double high = 0;
    for (double x = 6.2; x < 7.5; x += 0.25) for (double y = -0.5; y < 0.5; y += 0.25) {
        const TerrainCell* q = second.sheet()->at(x, y);
        hard += q->kind == static_cast<uint8_t>(GroundKind::HARD);
        if (q->flags & TerrainCell::SEEN) high = std::max(high, static_cast<double>(q->up));
    }
    std::printf("rock: %d cells hard, ground there at most %.2f m high\n", hard, high);
    CHECK(hard >= 2 && high < 0.3);
    // A network without the kinds still gives heights.
    TerrainMap third;
    CHECK(third.add(world::look(g, p, c, 7, 0.4f, false), world::view(g, p, c, 60, 0.01, rng)));
    CHECK((third.sheet()->at(8, 0)->flags & TerrainCell::SEEN) && third.sheet()->at(8, 0)->kind == static_cast<uint8_t>(GroundKind::UNKNOWN));
}

void testPoints() {
    Ground g;
    g.up = [](double x, double) { return 0.15 * x; };
    std::mt19937 rng(10);
    TerrainMap map;
    const world::Camera c;
    const SlamPose p = world::poseAt(g, 0, 0, 0);
    map.add(world::view(g, p, c, 120, 0.03, rng, 12));
    const Errors e = compare(g, *map.sheet(), 2, 8, -3, 3);
    std::printf("points alone: %d cells, height 68 %% within %.2f m\n", e.cells, e.typical);
    CHECK(e.cells > 50 && e.typical < 0.1);
    TerrainMap none;
    none.add(world::view(g, p, c, 4, 0.03, rng, 12));          // four points are no ground
    CHECK(none.sheet() && compare(g, *none.sheet(), 0, 10, -5, 5).cells == 0);
}

void testCost() {
    Ground g;
    g.up = [](double x, double y) { return 0.2 * std::sin(x / 2) + 0.1 * std::sin(y); };
    const world::Camera c;
    std::mt19937 rng(11);
    std::vector<std::pair<GroundLook, SlamView>> looks;
    for (int i = 0; i < 12; ++i) {
        SlamPose p = world::poseAt(g, i, 0, 0);
        p.way = i;
        p.t = i;
        looks.emplace_back(world::look(g, p, c), world::view(g, p, c, 120, 0.03, rng));
    }
    const long before = in_use;
    most_in_use = before;
    std::vector<double> ms;
    TerrainMap map;
    for (int round = 0; round < 5; ++round) for (const auto& [l, v] : looks) {
        const std::clock_t t = std::clock();       // work of this program alone, whatever else the computer does
        map.add(l, v);
        ms.push_back(1000.0 * static_cast<double>(std::clock() - t) / CLOCKS_PER_SEC);
    }
    const double mb = static_cast<double>(most_in_use - before) / 1e6;
    std::sort(ms.begin(), ms.end());
    std::printf("one look: %.1f ms, 95 %% of them below %.1f ms; map %.1f MB at most\n", ms[ms.size() / 2], ms[ms.size() * 95 / 100], mb);
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    CHECK(ms[ms.size() / 2] < 12);
#endif
    CHECK(mb < 6);
}

void testReaders() {
    // The screen reads while the map is being written.
    const Ground flat;
    const world::Camera c;
    std::mt19937 rng(12);
    TerrainMap map;
    std::atomic<bool> stop{false};
    std::atomic<int> read{0};
    std::thread screen([&] {
        uint32_t last = 0;
        while (!stop) {
            const auto s = map.sheet();
            if (!s) continue;
            CHECK(s->version >= last && s->cells.size() == 240 * 240);
            last = s->version;
            terrainAhead(*s, SlamPose{});
            ++read;
        }
    });
    for (int i = 0; i < 20; ++i) {
        const SlamPose p = world::poseAt(flat, i, 0, 0);
        map.add(world::look(flat, p, c), world::view(flat, p, c, 40, 0.01, rng));
        map.drove(p, 1.4f, 0);
    }
    while (read < 3) std::this_thread::yield();
    stop = true;
    screen.join();
}

} // namespace

int main() {
    testFlat();
    testSlopes();
    testDitch();
    testCrest();
    testWheels();
    testLeaningPhone();
    testRolling();
    testForgets();
    testKinds();
    testPoints();
    testCost();
    testReaders();
    return REPORT();
}
