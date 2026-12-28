#include "check.hpp"
#include "../../src/vision/users.hpp"
#include <algorithm>
#include <array>
#include <numeric>

using namespace miles;

namespace {

constexpr float kPi = 3.14159265f;

float raw(float probability) { return std::log(probability / (1 - probability)); }

/// Maps of a network with 96 x 64 input in which nothing is seen.
struct Fake {
    std::vector<float> box[3], score[3], face[3], light_box, light_score;
    users::Maps maps;
    Fake() {
        for (int k = 0; k < 3; ++k) {
            const int step = 8 << k, rows = 64 / step, columns = 96 / step;
            const size_t n = static_cast<size_t>(rows * columns);
            box[k].assign(n * 4, 0.0f);
            score[k].assign(n * 9, -12.0f);
            face[k].assign(n * users::kFace, 0.0f);
            maps.box[k] = {box[k].data(), rows, columns};
            maps.score[k] = {score[k].data(), rows, columns};
            maps.face[k] = {face[k].data(), rows, columns};
        }
        light_box.assign(96 * 4, 0.0f);
        light_score.assign(96 * 9, -12.0f);
        maps.light_box = {light_box.data(), 8, 12};
        maps.light_score = {light_score.data(), 8, 12};
    }
    /// A road user in one cell; kind: 0 person, 1 bicycle, 2 car, 3 motorcycle, 4 bus, 5 train, 6 lorry.
    void user(int k, int row, int column, int kind, float p, float heading, float wide = 1) {
        const size_t c = static_cast<size_t>(row * maps.box[k].columns + column);
        float *b = &box[k][c * 4], *s = &score[k][c * 9], *f = &face[k][c * users::kFace];
        b[0] = b[1] = 0.5f;
        b[2] = std::log(wide);
        s[0] = raw(p);
        s[1 + kind] = raw(0.99f);
        for (int i = 0; i < 16; ++i) f[i] = 12 * std::cos(heading - static_cast<float>(i) * kPi / 8);      // as in the training
        f[16] = std::log(2.0f);
    }
    void light(int row, int column, float p, int colour, float colour_raw, int arrow, float arrow_raw) {
        const size_t c = static_cast<size_t>(row * 12 + column);
        float *b = &light_box[c * 4], *s = &light_score[c * 9];
        b[0] = b[1] = 0.5f;
        b[3] = std::log(2.5f);
        s[0] = raw(p);
        std::fill(s + 1, s + 9, 0.0f);
        s[1 + colour] = colour_raw;
        s[6 + arrow] = arrow_raw;
    }
};

const yolox::Look kPlain{{0, 0, 96, 64}, 1.0f, false};

void roadUsers() {
    Fake f;
    std::vector<Detection> d;
    users::decode(f.maps, kPlain, d);
    CHECK(d.empty());
    f.user(1, 2, 3, 2, 0.9f, -1.2f, 1.5f);
    users::decode(f.maps, {{100, 40, 192, 128}, 2.0f, true}, d);
    CHECK(d.size() == 1);
    if (d.size() != 1) return;
    CHECK(d[0].cls == ObjClass::CAR && d[0].from_crop);
    NEAR(d[0].score, 0.9 * 0.99, 1e-3);
    NEAR((d[0].box.x0 + d[0].box.x1) / 2, 100 - 0.5 + 3.5 * 32, 1e-3);
    NEAR((d[0].box.y0 + d[0].box.y1) / 2, 40 - 0.5 + 2.5 * 32, 1e-3);
    NEAR(d[0].box.width(), 48, 1e-3);
    yolox::suppress(d);
    NEAR(d[0].heading, -1.2, 0.01);
    NEAR(d[0].heading_sigma, 0.06, 0.03);
    NEAR(std::accumulate(d[0].facing.begin(), d[0].facing.end(), 0.0), 1, 1e-4);
    NEAR(d[0].length, 8.8, 1e-3);
    NEAR(d[0].width, 1.9, 1e-3);
    NEAR(d[0].height, 1.6, 1e-3);

    // Every channel means the kind it should mean.
    const ObjClass kinds[] = {ObjClass::PERSON, ObjClass::BICYCLE, ObjClass::CAR, ObjClass::MOTORCYCLE, ObjClass::BUS, ObjClass::BUS, ObjClass::TRUCK};
    for (int k = 0; k < 7; ++k) {
        Fake one;
        one.user(0, 1, 1, k, 0.8f, 0);
        d.clear();
        users::decode(one.maps, kPlain, d);
        CHECK(d.size() == 1 && d[0].cls == kinds[k]);
    }
    // Damaged numbers are no direction, but the road user stays.
    for (float bad : {NAN, INFINITY}) {
        f.face[1][(2 * 6 + 3) * users::kFace + 5] = bad;
        d.clear();
        users::decode(f.maps, kPlain, d);
        yolox::suppress(d);
        CHECK(d.size() == 1 && !std::isfinite(d[0].heading_sigma) && d[0].length == 0 && d[0].facing[0] == 0);
    }
    f.box[1][(2 * 6 + 3) * 4 + 2] = NAN;
    d.clear();
    users::decode(f.maps, kPlain, d);
    CHECK(d.empty());
}

/// One cell that is sure of a direction, `turned`: how likely it takes the opposite one for right.
Detection facing(float heading, float turned = 0, Box b = {10, 10, 30, 30}) {
    Detection d;
    d.score = 0.8f;
    d.box = b;
    d.length = 4;
    float sum = 0;
    for (size_t i = 0; i < 16; ++i) {
        const float off = heading - static_cast<float>(i) * kPi / 8;
        sum += d.facing[i] = (1 - turned) * std::exp(12 * std::cos(off)) + turned * std::exp(-12 * std::cos(off));
    }
    for (float& p : d.facing) p /= sum;
    return d;
}

void directions() {
    // Every direction comes back, also between two of the 16.
    for (float h = -3.1f; h < 3.14f; h += 0.05f) {
        std::vector<Detection> d{facing(h)};
        yolox::suppress(d);
        CHECK(d.size() == 1);
        NEAR(std::remainder(d[0].heading - h, 2 * kPi), 0, 0.02);
        CHECK(d[0].heading_sigma < 0.12f);
    }
    // Two cells around the jump from +180 to -180 degrees: the mean is 180, not 0.
    std::vector<Detection> d{facing(kPi - 0.1f), facing(-kPi + 0.1f)};
    yolox::suppress(d);
    CHECK(d.size() == 1);
    NEAR(std::fabs(d[0].heading), kPi, 0.02);
    NEAR(d[0].length, 4, 1e-4);
    // Front or rear: the more likely one, not the middle; the other one stays in `facing`.
    d = {facing(0.3f, 0.3f)};
    yolox::suppress(d);
    NEAR(d[0].heading, 0.3, 0.03);
    CHECK(d[0].facing[9] > 0.15f);
    // Half and half: nobody knows the front, but how it stands is as sure as before.
    d = {facing(0.3f, 0.5f)};
    yolox::suppress(d);
    NEAR(std::remainder(d[0].heading, kPi), 0.3, 0.05);
    CHECK(d[0].heading_sigma < 0.4f);
    // Cells that contradict each other completely: no answer.
    d = {facing(0), facing(1.6f), facing(kPi)};
    yolox::suppress(d);
    CHECK(d.size() == 1 && !std::isfinite(d[0].heading_sigma) && d[0].length > 0);
    // A plain YOLOX knows nothing about directions.
    Detection plain;
    plain.score = 0.5f;
    plain.box = {10, 10, 30, 30};
    d = {plain};
    yolox::suppress(d);
    CHECK(d.size() == 1 && !std::isfinite(d[0].heading_sigma) && d[0].length == 0);
    // Enlarged view: its box, but the surer direction of both.
    Detection sure = facing(0.5f), unsure = facing(2);
    sure.heading = 0.5f;
    sure.heading_sigma = 0.1f;
    unsure.heading = 2;
    unsure.heading_sigma = 0.6f;
    d = {sure};
    yolox::merge(d, {unsure}, {0, 0, 64, 64}, 1, 640, 480);
    CHECK(d.size() == 1 && d[0].facing == sure.facing);
    NEAR(d[0].heading, 0.5, 1e-5);
    // Rider and cycle become one; the direction of the rider is taken if it is surer.
    Detection bike = facing(0.3f, 0, {100, 140, 160, 200}), rider = facing(0.1f, 0, {110, 100, 150, 180});
    bike.heading = 0.3f;
    bike.heading_sigma = 0.9f;
    rider.heading = 0.1f;
    rider.heading_sigma = 0.2f;
    bike.cls = ObjClass::BICYCLE;
    rider.cls = ObjClass::PERSON;
    d = {bike, rider};
    yolox::finish(d, {0, 0, 640, 480}, 640, 480);
    CHECK(d.size() == 1 && d[0].cls == ObjClass::BICYCLE);
    NEAR(d[0].heading, 0.1, 1e-5);
}

void lights() {
    Fake f;
    f.light(3, 5, 0.8f, 3, 4, 0, 5);
    f.light(3, 6, 0.6f, 0, 4, 1, 5);                    // the neighbour cell, another opinion: same light
    f.box[0][0] = 0;
    f.light_box[(3 * 12 + 6) * 4] = -0.4f;
    f.light(6, 1, 0.7f, 0, 0.3f, 2, 0.5f);              // seen, but neither colour nor arrow are sure
    f.light(0, 0, 0.2f, 0, 9, 1, 9);                    // too weak
    std::vector<SeenLight> l;
    users::decodeLights(f.maps, kPlain, l);
    CHECK(l.size() == 3);
    users::suppressLights(l);
    CHECK(l.size() == 2);
    if (l.size() != 2) return;
    CHECK(l[0].colour == LightColour::GREEN && l[0].arrow == -1);
    CHECK(l[0].colour_score > 0.9f);
    NEAR((l[0].box.x0 + l[0].box.x1) / 2, 5.5 * 8 - 0.5, 1e-3);
    NEAR(l[0].box.height(), 20, 1e-3);
    CHECK(l[1].colour == LightColour::UNKNOWN && l[1].arrow == 0);
    std::vector<SeenLight> twice(3);                          // housing, lamps alone, and the light beside it
    twice[0].box = {907, 144, 968, 261}; twice[0].score = 0.95f;
    twice[1].box = {928, 176, 952, 214}; twice[1].score = 0.96f;
    twice[2].box = {970, 144, 1031, 261}; twice[2].score = 0.5f;
    std::vector<SeenLight> closer(1);                         // enlarged view: again only the lamps
    closer[0].box = {921, 160, 958, 232}; closer[0].score = 0.7f;
    users::suppressLights(twice);
    CHECK(twice.size() == 2 && twice[0].score == 0.96f && twice[1].score == 0.5f);
    CHECK(twice[0].box.x0 == 907);                            // the place is that of the whole light
    users::mergeLights(twice, closer, {0, 0, 1920, 1200}, 1.0f, 1920, 1200);
    CHECK(twice.size() == 2);
    const LightColour colours[] = {LightColour::RED, LightColour::RED_YELLOW, LightColour::YELLOW, LightColour::GREEN, LightColour::OFF};
    for (int c = 0; c < 5; ++c) {
        Fake one;
        one.light(1, 1, 0.9f, c, 6, 2, 6);
        l.clear();
        users::decodeLights(one.maps, kPlain, l);
        CHECK(l.size() == 1 && l[0].colour == colours[c] && l[0].arrow == 1);
    }

    // The enlarged view wins, except where it does not know the colour; what its edge cuts does not count.
    SeenLight far, near;
    far.box = {200, 100, 206, 114};
    far.score = 0.9f;
    far.colour = LightColour::RED;
    near.box = {200.5f, 100.5f, 205.5f, 114};
    near.score = 0.5f;
    std::vector<SeenLight> whole{far};
    users::mergeLights(whole, {near}, {150, 80, 100, 80}, 0.5f, 640, 480);
    CHECK(whole.size() == 1 && whole[0].colour == LightColour::RED && whole[0].score == 0.9f && whole[0].box.x0 == 200.5f);
    near.colour = LightColour::GREEN;
    users::mergeLights(whole, {near}, {150, 80, 100, 80}, 0.5f, 640, 480);
    CHECK(whole.size() == 1 && whole[0].colour == LightColour::GREEN);
    SeenLight cut = near;
    cut.box = {230, 81, 236, 95};
    users::mergeLights(whole, {cut}, {150, 80, 100, 80}, 0.5f, 640, 480);
    CHECK(whole.size() == 1);
}

using Colour = std::array<uint8_t, 3>;

void fill(Image& image, int x0, int y0, int x1, int y1, Colour c) {
    for (int y = std::max(0, y0); y < std::min(image.height(), y1); ++y) for (int x = std::max(0, x0); x < std::min(image.width(), x1); ++x)
        std::copy(c.begin(), c.end(), image.rgb.begin() + (y * image.width() + x) * 3);
}

/// What the network says about a housing of 12 x 30 pixels, looked at again with `lamp` in the upper (0), middle (1) or lower (2) third.
LightColour checked(LightColour said, int third, Colour lamp, Colour housing = {30, 34, 40}, Colour sky = {120, 140, 165}, Box box = {39.5f, 19.5f, 51.5f, 49.5f},
                    bool dark = false) {
    Image image;
    image.cam.width = 100;
    image.cam.height = 80;
    image.rgb.resize(100 * 80 * 3);
    fill(image, 0, 0, 100, 80, sky);
    fill(image, 40, 20, 52, 50, housing);
    if (third >= 0) fill(image, 43, 22 + 10 * third, 49, 28 + 10 * third, lamp);
    std::vector<SeenLight> l(1);
    l[0].box = box;
    l[0].colour = said;
    l[0].colour_score = 0.9f;
    users::checkColours(image, l, dark);
    CHECK(l[0].dark == dark);
    CHECK((l[0].colour == LightColour::UNKNOWN) == (l[0].colour_score == 0) || said == LightColour::UNKNOWN);
    return l[0].colour;
}

void coloursThatCanBeSeen() {
    constexpr auto kRed = LightColour::RED, kGreen = LightColour::GREEN, kYellow = LightColour::YELLOW, kBoth = LightColour::RED_YELLOW,
                   kNone = LightColour::UNKNOWN, kOff = LightColour::OFF;
    CHECK(checked(kRed, 0, {230, 40, 50}) == kRed);
    CHECK(checked(kRed, 0, {255, 205, 160}) == kRed);                      // too bright for the camera
    CHECK(checked(kYellow, 1, {250, 190, 60}) == kYellow);
    CHECK(checked(kBoth, 0, {240, 60, 50}) == kBoth);
    CHECK(checked(kGreen, 2, {40, 220, 190}) == kGreen);
    CHECK(checked(kGreen, 2, {10, 60, 50}) == kGreen);                     // dark day
    CHECK(checked(kGreen, 2, {180, 255, 250}) == kGreen);                  // too bright for the camera
    CHECK(checked(kGreen, 2, {60, 230, 200}, {60, 220, 190}, {40, 200, 170}) == kGreen);       // at night its glow fills everything
    // At night the glow has the colour, the lamp itself is white: that is not the other colour.
    CHECK(checked(kGreen, 2, {255, 235, 225}, {150, 20, 30}, {110, 15, 20}) == kNone);
    CHECK(checked(kRed, 0, {235, 255, 250}, {20, 150, 130}, {10, 110, 95}) == kNone);
    CHECK(checked(kRed, 0, {255, 215, 205}, {150, 20, 30}, {110, 15, 20}) == kRed);
    CHECK(checked(kYellow, 1, {255, 235, 120}, {200, 25, 35}, {110, 15, 20}) == kNone);        // the lamp of a red light, too bright
    CHECK(checked(kYellow, 1, {255, 235, 120}, {150, 95, 20}, {110, 70, 15}) == kYellow);
    CHECK(checked(kGreen, -1, {}) == kNone);                               // the back of a light before the sky
    CHECK(checked(kGreen, -1, {}, {30, 34, 40}, {120, 140, 165}, {36.5f, 17.5f, 50.5f, 49.5f}) == kNone);      // box not exact
    CHECK(checked(kGreen, 0, {230, 40, 50}) == kNone);                     // the other end of the housing
    CHECK(checked(kRed, 2, {40, 220, 190}) == kNone);
    CHECK(checked(kRed, -1, {}) == kNone && checked(kYellow, -1, {}) == kNone);
    CHECK(checked(kOff, -1, {}) == kOff && checked(kNone, 0, {230, 40, 50}) == kNone);
    // Boxes that leave the picture or have hardly any pixels.
    for (const Box b : {Box{-30, -30, -10, -5}, Box{95, 70, 130, 120}, Box{200, 200, 210, 230}, Box{40, 20, 41, 21}, Box{-1e6f, -1e6f, 1e6f, 1e6f}})
        CHECK(checked(kGreen, -1, {}, {30, 34, 40}, {120, 140, 165}, b) == kNone);
    Image nothing;
    std::vector<SeenLight> l(1);
    l[0].colour = kGreen;
    users::checkColours(nothing, l, true);
}

/// By night only what shines in the colour of a signal has one.
void coloursInTheDark() {
    constexpr auto kRed = LightColour::RED, kGreen = LightColour::GREEN, kYellow = LightColour::YELLOW, kNone = LightColour::UNKNOWN;
    const Colour housing{12, 12, 14}, sky{8, 9, 12};
    const Box box{39.5f, 19.5f, 51.5f, 49.5f};
    const auto night = [&](LightColour said, int third, Colour lamp, Colour around) { return checked(said, third, lamp, around, sky, box, true); };
    const auto day = [&](LightColour said, int third, Colour lamp, Colour around) { return checked(said, third, lamp, around, sky, box); };
    CHECK(night(kGreen, 2, {40, 230, 215}, housing) == kGreen);
    CHECK(night(kGreen, 2, {235, 255, 250}, {20, 150, 135}) == kGreen);        // white in the middle, green around
    CHECK(night(kRed, 0, {235, 50, 40}, housing) == kRed);
    CHECK(night(kRed, 0, {255, 225, 215}, {150, 25, 25}) == kRed);
    // A lit sign is green without blue, or has too much of it.
    CHECK(day(kGreen, 2, {40, 230, 130}, housing) == kGreen && night(kGreen, 2, {40, 230, 130}, housing) == kNone);
    CHECK(day(kGreen, 2, {235, 255, 250}, {60, 160, 60}) == kGreen && night(kGreen, 2, {235, 255, 250}, {60, 160, 60}) == kNone);
    CHECK(night(kGreen, 2, {200, 255, 205}, {20, 150, 135}) == kNone);
    CHECK(night(kGreen, 2, {0, 136, 250}, {0, 50, 110}) == kNone);
    CHECK(night(kGreen, 2, {60, 190, 235}, housing) == kGreen);                // of a camera that sees everything bluer
    CHECK(day(kGreen, 2, {10, 120, 112}, housing) == kGreen && night(kGreen, 2, {10, 120, 112}, housing) == kNone);        // does not shine itself
    CHECK(day(kGreen, 2, {170, 250, 240}, housing) == kGreen && night(kGreen, 2, {170, 250, 240}, housing) == kNone);      // a white lamp
    // Street lamps are orange or yellowish white.
    CHECK(day(kRed, 0, {250, 140, 70}, housing) == kRed && night(kRed, 0, {250, 140, 70}, housing) == kNone);
    CHECK(day(kRed, 0, {110, 20, 20}, housing) == kRed && night(kRed, 0, {110, 20, 20}, housing) == kNone);
    // The middle of a bright red lamp looks yellow.
    CHECK(day(kYellow, 1, {255, 235, 120}, {200, 25, 35}) == kNone && night(kYellow, 1, {255, 235, 120}, {200, 25, 35}) == kRed);
    CHECK(night(kYellow, 1, {250, 190, 60}, housing) == kYellow);
    CHECK(night(kYellow, 1, {250, 245, 235}, housing) == kNone);
}

} // namespace

int main() {
    roadUsers();
    directions();
    lights();
    coloursThatCanBeSeen();
    coloursInTheDark();
    return REPORT();
}
