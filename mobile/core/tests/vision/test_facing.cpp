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

using Colour = std::array<uint8_t, 3>;

/// A dark street with a car at 100, 60, 160, 100 that is said to drive away (or to come), with these lamps left and right and this number plate.
bool against(bool coming, Colour left, Colour right, Colour plate, ObjClass cls = ObjClass::CAR, float turned = 0) {
    Image image;
    image.cam.width = 200;
    image.cam.height = 150;
    image.rgb.assign(200 * 150 * 3, 20);
    const auto paint = [&](int x, int y, Colour c) {
        for (int row = y; row < y + 4; ++row) for (int k = x; k < x + 6; ++k) std::copy(c.begin(), c.end(), &image.rgb[static_cast<size_t>((row * 200 + k) * 3)]);
    };
    paint(106, 80, left);
    paint(148, 80, right);
    paint(127, 82, plate);
    Detection d = at(100, 60, 160, 100);
    d.cls = cls;
    d.heading = (coming ? 3.1f : 0.1f) + turned;
    d.heading_sigma = 0.1f;
    return facing::againstLamps(image, d);
}

void lamps() {
    constexpr Colour kWhite{250, 250, 255}, kRed{230, 40, 50}, kPink{255, 130, 140}, kDark{20, 20, 20};
    CHECK(against(false, kWhite, kWhite, kDark) && !against(true, kWhite, kWhite, kWhite));
    CHECK(against(true, kRed, kRed, kWhite) && !against(false, kRed, kRed, kWhite));
    CHECK(against(true, kPink, kPink, kWhite));                // too bright for the camera
    CHECK(!against(false, kWhite, kDark, kWhite) && !against(true, kRed, kDark, kDark));       // one alone can be anything
    CHECK(!against(false, kDark, kDark, kWhite) && !against(true, kDark, kDark, kWhite));      // the number plate
    CHECK(!against(false, kWhite, kWhite, kDark, ObjClass::CAR, 1.5f));                        // seen from the side
    CHECK(!against(false, kWhite, kWhite, kDark, ObjClass::PERSON));
    Detection d = at(-50, -20, 500, 300);                      // reaches out of the picture; no picture at all
    d.heading_sigma = 0.1f;
    CHECK(!facing::againstLamps(Image(), d));
    Image dark;
    dark.cam.width = dark.cam.height = 40;
    dark.rgb.assign(40 * 40 * 3, 20);
    CHECK(!facing::againstLamps(dark, d));
}

} // namespace

int main() {
    lamps();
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
    car.cls = ObjClass::CAR;
    facing::doubt(car, false, false, 1920);
    CHECK(car.facing[4] > 0.9f);
    facing::doubt(car, true, true, 1920);                     // at night only the closer look counts
    CHECK(car.facing[4] > 0.9f && car.heading_sigma < 0.2f);
    facing::doubt(car, false, true, 1920);
    CHECK(car.facing[4] == 0 && car.heading_sigma == kInf && car.length > 0);

    // Damaged numbers change nothing.
    raw[2] = NAN;
    const float before = d.heading;
    facing::take(raw.data(), d);
    CHECK(d.heading == before && d.facing[4] > 0.9f);
    return REPORT();
}
