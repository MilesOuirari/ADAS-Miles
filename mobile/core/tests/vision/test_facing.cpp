#include "check.hpp"
#include <algorithm>
#include <array>
#include "../../src/vision/facing.hpp"
#include "../../src/vision/yolox.hpp"

using namespace miles;

namespace {

Detection at(float x0, float y0, float x1, float y1) {
    Detection d;
    d.box = {x0, y0, x1, y1};
    return d;
}

/// A look at a vehicle of this height that is said to face there, 0..15, and stands almost surely so.
Detection look(float height, size_t way, float share = 0.9f) {
    Detection d = at(0, 0, 1.2f * height, height);
    d.facing.fill((1 - share) / 15);
    d.facing[way] = share;
    d.heading = 6.2832f * static_cast<float>(way) / 16;
    d.heading_sigma = 0.1f;
    return d;
}
/// Says nothing about the front any more, but still how it stands.
bool eitherWay(const Detection& d, size_t way) {
    bool same = true;
    float sum = 0;
    for (size_t k = 0; k < 16; ++k) { same = same && d.facing[k] == d.facing[(k + 8) % 16]; sum += d.facing[k]; }
    NEAR(sum, 1, 1e-4);
    return same && d.facing[way] > 0.4f && d.facing[(way + 4) % 16] < 0.05f;
}

/// Which end is the front can only be seen close up and by day.
void fronts() {
    for (const size_t way : {size_t{0}, size_t{8}, size_t{3}}) {
        Detection day = look(80, way), dark = day, whole = day, small = look(48, way), just = look(52, way);
        facing::doubt(day, true, false, 1280);
        CHECK(day.facing[way] > 0.8f);
        facing::doubt(just, true, false, 1280);
        CHECK(just.facing[way] > 0.8f);
        facing::doubt(dark, true, true, 1280);                 // two lamps are all there is
        CHECK(eitherWay(dark, way) && dark.dark && !day.dark);
        facing::doubt(whole, false, false, 1280);              // only the coarse look at the whole picture
        CHECK(eitherWay(whole, way));
        facing::doubt(small, true, false, 1280);
        CHECK(eitherWay(small, way));
    }
    // Two-wheelers and people: nothing at all is left of a doubtful look.
    for (const ObjClass cls : {ObjClass::PERSON, ObjClass::BICYCLE, ObjClass::MOTORCYCLE}) {
        Detection day = look(120, 4), dark = day;
        day.cls = dark.cls = cls;
        facing::doubt(day, true, false, 1280);
        CHECK(day.facing[4] > 0.8f && day.heading_sigma < 1);
        facing::doubt(dark, true, true, 1280);
        CHECK(dark.facing[4] == 0 && dark.heading_sigma == kInf);
    }
}

} // namespace

int main() {
    // A square with room around the longer side, clipped at the edge of the picture.
    const Part p = facing::around({99.5f, 99.5f, 199.5f, 149.5f}, 640, 480);
    CHECK(p.width == p.height && std::abs(p.width - 115) <= 1);
    NEAR(p.x + p.width / 2.0, 150, 1);
    NEAR(p.y + p.height / 2.0, 125, 1);
    const Part q = facing::around({-0.5f, 379.5f, 99.5f, 479.5f}, 640, 480);
    CHECK(q.x == 0 && q.y + q.height == 480 && q.width < 115 && q.width >= 100);
    CHECK(facing::around({10, 10, 10, 10}, 640, 480).width == 0);
    CHECK(facing::around({NAN, 10, 30, 30}, 640, 480).width == 0);

    // All of them if there are few; else the large ones always and the others in turn. Tiny ones never.
    std::vector<Detection> found;
    for (int k = 0; k < 9; ++k) found.push_back(at(0, 0, 20.0f + static_cast<float>(k), 20.0f + static_cast<float>(k)));
    found.push_back(at(0, 0, 8, 8));
    CHECK(facing::choose(found, 9, 0).size() == 9);
    CHECK(facing::choose(found, 0, 0).empty());
    std::vector<int> seen(found.size(), 0);
    for (unsigned round = 0; round < 7; ++round) {
        const auto some = facing::choose(found, 4, round);
        CHECK(some.size() == 4 && some[0] == 8 && some[1] == 7);
        for (const size_t i : some) ++seen[i];
    }
    CHECK(seen[9] == 0);
    for (size_t i = 0; i < 7; ++i) CHECK(seen[i] == 2);

    // Direction and size.
    std::vector<float> raw(facing::kNumbers, 0.0f);
    raw[4] = 8;                                               // to the right
    raw[17] = std::log(2.0f / 1.9f);
    Detection d = found[8];
    facing::take(raw.data(), d);
    NEAR(d.heading, 1.5708, 0.02);
    CHECK(d.heading_sigma < 0.2f);
    NEAR(d.length, 4.4, 1e-3);
    NEAR(d.width, 2.0, 1e-3);

    // One that is cut by the edge of the picture keeps the size it had.
    Detection cut = found[8];
    cut.truncated = true;
    cut.length = 9;
    facing::take(raw.data(), cut);
    CHECK(cut.length == 9 && cut.heading_sigma < 0.2f);

    // People: only close up and only if it is clear.
    Detection man = at(0, 0, 40, 100);
    man.cls = ObjClass::PERSON;
    facing::take(raw.data(), man);
    Detection far = man, dull = man, car = man;
    facing::doubt(man, true, false, 1280);
    CHECK(man.heading_sigma < 0.2f && man.facing[4] > 0.9f);
    facing::doubt(far, true, false, 1920);
    CHECK(far.heading_sigma == kInf && far.facing[4] == 0);
    dull.facing.fill(1.0f / 16);
    facing::doubt(dull, true, false, 1280);
    CHECK(dull.facing[0] == 0);
    dull = car;
    facing::doubt(dull, false, false, 1280);
    CHECK(dull.facing[4] == 0);
    Detection bike = car;                                     // no least height, but it has to be clear
    bike.cls = ObjClass::BICYCLE;
    facing::doubt(bike, true, false, 1920);
    CHECK(bike.facing[4] > 0.9f);
    facing::doubt(bike, false, false, 1920);
    CHECK(bike.facing[4] == 0 && bike.heading_sigma == kInf);
    fronts();

    // Damaged numbers change nothing.
    raw[2] = NAN;
    const float before = d.heading;
    facing::take(raw.data(), d);
    CHECK(d.heading == before && d.facing[4] > 0.9f);
    return REPORT();
}
