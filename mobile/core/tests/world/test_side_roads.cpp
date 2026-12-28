/// Junctions, side roads and what must not be taken for one: bus stops, driveways, car parks, hidden ground.
#include "check.hpp"
#include "street.hpp"

using namespace miles;
using street::Drive;
using street::Street;

namespace {

/// Our road is 7 m wide, we drive in its right half; pavements of 2 m, then grass. `more` adds road.
Street withRoad(std::function<Surface(double, double)> more) {
    Street s;
    s.ground = [more](double u, double v) {
        if (v > -5.25 && v < 1.75) return Surface::ROAD;
        const Surface extra = more(u, v);
        if (extra != Surface::OTHER) return extra;
        return v > -7.25 && v < 3.75 ? Surface::SIDEWALK : Surface::GREEN;
    };
    return s;
}

/// The arm nearest to a place on the map, or null.
const RoadArm* armAt(const Drive& d, const Surroundings& m, double u, double v, float within) {
    double x, y;
    d.seen(u, v, x, y);
    const RoadArm* best = nullptr;
    for (const RoadArm& a : m.arms) if (std::hypot(a.x - x, a.y - y) < within && (!best || a.confidence > best->confidence)) best = &a;
    return best;
}

float most(const Surroundings& m) {
    float c = 0;
    for (const RoadArm& a : m.arms) c = std::max(c, a.confidence);
    return c;
}

/// Side road to the right at u = 60, 5 m wide, at different angles.
void sideRoad() {
    for (double lean : {0.0, 0.5, -0.4}) {
        const Street s = withRoad([lean](double u, double v) {
            const double along = v * std::cos(lean) + (u - 60) * std::sin(lean), off = (u - 60) * std::cos(lean) - v * std::sin(lean);
            return along > 0 && std::fabs(off) < 2.5 ? Surface::ROAD : Surface::OTHER;
        });
        Drive d(s);
        d.pitch_noise = 0.003f;
        d.label_noise = 0.02f;
        float best = 0, seen_at = 0;
        RoadArm found;
        while (d.car.u < 56) {
            d.go(0.1);
            const RoadArm* a = armAt(d, *d.map.current(), 60, 1.75, 4);
            if (!a) continue;
            if (seen_at <= 0 && a->confidence > 0.5f) seen_at = static_cast<float>(60 - d.car.u);
            if (a->confidence >= best) { best = a->confidence; found = *a; }
        }
        CHECK(best > 0.7f);
        CHECK(seen_at > 14);
        NEAR(found.width, 5, 1.3);
        NEAR(found.heading, 1.5708 + -lean, 0.25);
        CHECK(d.map.current()->arms.size() <= 2);
        // Where it leaves there is no edge.
        bool gap = false;
        for (const uint8_t o : d.map.current()->right.open) gap = gap || o;
        CHECK(gap || d.map.current()->right.points.back().x < 8);
    }
}

/// Crossroads: one arm on each side.
void crossroads() {
    const Street s = withRoad([](double u, double) { return std::fabs(u - 60) < 3 ? Surface::ROAD : Surface::OTHER; });
    Drive d(s);
    d.go(4.6);
    const auto m = d.map.current();
    const RoadArm *right = armAt(d, *m, 60, 1.75, 4), *left = armAt(d, *m, 60, -5.25, 4);
    CHECK(right && right->confidence > 0.6f && left && left->confidence > 0.6f);
    if (!right || !left) return;
    NEAR(right->heading, 1.57, 0.25);
    NEAR(left->heading, -1.57, 0.25);
    CHECK(m->arms.size() == 2);
}

/// Our road ends at another one: an arm to each side.
void tJunction() {
    Street s;
    s.ground = [](double u, double v) {
        if ((v > -5.25 && v < 1.75 && u < 60) || (u >= 57 && u < 64)) return Surface::ROAD;
        return Surface::GREEN;
    };
    Drive d(s);
    d.speed = 8;
    d.go(5.5);
    const auto m = d.map.current();
    int left = 0, right = 0;
    for (const RoadArm& a : m->arms) if (a.confidence > 0.4f) (a.heading > 0 ? right : left) += 1;
    CHECK(left == 1 && right == 1);
}

/// What widens the road without leading away from it is no side road.
void noSideRoad() {
    const std::function<Surface(double, double)> kinds[] = {
        [](double u, double v) { return u > 50 && u < 68 && v > 0 && v < 4.4 ? Surface::ROAD : Surface::OTHER; },           // bus stop
        [](double u, double v) { return std::fabs(u - 60) < 1.5 && v > 0 && v < 11 ? Surface::ROAD : Surface::OTHER; },     // driveway to a garage
        [](double u, double v) { return std::fabs(u - 60) < 2.5 && v > 0 && v < 10 ? Surface::ROAD : Surface::OTHER; },     // entrance to a yard
        [](double u, double v) { return u > 50 && u < 75 && v > 1.7 && v < 22 ? Surface::PARKING : Surface::OTHER; },       // car park
        [](double u, double v) { return u > 40 && v > 0 && v < 1.75 + std::min(3.2, (u - 40) * 0.1) ? Surface::ROAD : Surface::OTHER; },   // one more lane begins
    };
    for (const auto& kind : kinds) {
        const Street s = withRoad(kind);
        Drive d(s);
        d.pitch_noise = 0.003f;
        float worst = 0;
        while (d.car.u < 75) { d.go(0.1); worst = std::max(worst, most(*d.map.current())); }
        CHECK(worst < 0.4f);
    }
}

/// Parked cars and lorries hide the kerb and the pavement: that is not an opening.
void hiddenKerb() {
    Street s = withRoad([](double, double) { return Surface::OTHER; });
    for (double u : {40.0, 47.0, 54.0, 61.0}) {
        s.walls.push_back({u, 0.3, u, 1.9, 0, 1.5f, Surface::MOVING});
        s.walls.push_back({u, 0.3, u + 4.4, 0.3, 0, 1.5f, Surface::MOVING});
    }
    Drive d(s);
    d.pitch_noise = 0.003f;
    float worst = 0;
    while (d.car.u < 62) {
        d.tracks.clear();
        for (double u : {40.0, 47.0, 54.0, 61.0}) if (u > d.car.u + 3) {
            Track o;
            o.id = static_cast<uint32_t>(u);
            o.x = static_cast<float>(u - d.car.u - 1.7);
            o.y = 1.1f;
            o.vx = -d.speed;
            d.tracks.push_back(o);
        }
        d.go(0.1);
        worst = std::max(worst, most(*d.map.current()));
    }
    CHECK(worst < 0.4f);
}

/// A side road is not believed at once when it is found, but after a second.
void slowBelief() {
    const Street s = withRoad([](double u, double v) { return std::fabs(u - 45) < 2.5 && v > 0 ? Surface::ROAD : Surface::OTHER; });
    Drive d(s);
    float first = 0, last = 0;
    for (int i = 0; i < 36; ++i) {
        d.go(0.1);
        last = most(*d.map.current());
        if (first == 0) first = last;
    }
    CHECK(first > 0 && first < 0.5f);
    CHECK(last > 0.8f);
}

} // namespace

int main() {
    sideRoad();
    crossroads();
    tJunction();
    noSideRoad();
    hiddenKerb();
    slowBelief();
    return REPORT();
}
