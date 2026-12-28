#include "check.hpp"
#include "../../src/vision/yolox.hpp"
#include <algorithm>

using namespace miles;

namespace {

Detection found(ObjClass c, float score, Box b, bool crop = false) {
    Detection d;
    d.cls = c;
    d.score = score;
    d.box = b;
    d.from_crop = crop;
    return d;
}

/// Output of a 416x416 network in which one cell reports something.
struct Output {
    std::vector<float> v = std::vector<float>(static_cast<size_t>(yolox::cells(416, 416) * yolox::kValues), 0.0f);
    float* cell(int index) { return &v[static_cast<size_t>(index * yolox::kValues)]; }
};

void decoding() {
    CHECK(yolox::cells(416, 416) == 3549);
    CHECK(yolox::cells(640, 640) == 8400);
    CHECK(yolox::cells(480, 352) == 3465);
    Output o;
    float* p = o.cell(52 * 52 + 5 * 26 + 7);         // step 16, row 5, column 7
    p[0] = 0.25f; p[1] = 0.5f; p[2] = std::log(3.0f); p[3] = std::log(2.0f);
    p[4] = 0.9f; p[5 + 2] = 0.8f;
    yolox::Look look{{100, 50, 832, 832}, 2.0f, true};
    std::vector<Detection> d;
    yolox::decode(o.v.data(), 416, 416, look, d);
    CHECK(d.size() == 1);
    if (d.size() == 1) {
        CHECK(d[0].cls == ObjClass::CAR && d[0].from_crop);
        NEAR(d[0].score, 0.72, 1e-5);
        NEAR((d[0].box.x0 + d[0].box.x1) / 2, 100 + 7.25 * 32 - 0.5, 1e-3);
        NEAR((d[0].box.y0 + d[0].box.y1) / 2, 50 + 5.5 * 32 - 0.5, 1e-3);
        NEAR(d[0].box.width(), 96, 1e-3);
        NEAR(d[0].box.height(), 64, 1e-3);
    }
    // Which kind each COCO class becomes; everything else is no road user.
    struct { int coco; ObjClass cls; bool known; } kinds[] = {
        {0, ObjClass::PERSON, true}, {1, ObjClass::BICYCLE, true}, {2, ObjClass::CAR, true}, {3, ObjClass::MOTORCYCLE, true},
        {5, ObjClass::BUS, true}, {6, ObjClass::BUS, true}, {7, ObjClass::TRUCK, true}, {4, ObjClass::CAR, false},
        {9, ObjClass::CAR, false}, {11, ObjClass::CAR, false}, {79, ObjClass::CAR, false}};
    for (const auto& k : kinds) {
        std::fill(p + 5, p + yolox::kValues, 0.0f);
        p[5 + k.coco] = 0.9f;
        d.clear();
        yolox::decode(o.v.data(), 416, 416, look, d);
        CHECK(d.size() == (k.known ? 1u : 0u));
        if (k.known && !d.empty()) CHECK(d[0].cls == k.cls);
    }
    // Half car, half truck is still surely a vehicle.
    std::fill(p + 5, p + yolox::kValues, 0.0f);
    p[4] = 1; p[5 + 2] = 0.5f; p[5 + 7] = 0.45f;
    d.clear();
    yolox::decode(o.v.data(), 416, 416, look, d);
    CHECK(d.size() == 1 && d[0].cls == ObjClass::CAR);
    if (!d.empty()) NEAR(d[0].score, 1 - 0.5 * 0.55, 1e-5);
    // Damaged numbers never become a box.
    for (float bad : {NAN, INFINITY, 200.0f}) {
        p[2] = bad;
        d.clear();
        yolox::decode(o.v.data(), 416, 416, look, d);
        CHECK(d.empty());
    }
    p[2] = 0; p[4] = NAN;
    yolox::decode(o.v.data(), 416, 416, look, d);
    CHECK(d.empty());
}

void suppression() {
    std::vector<Detection> d{found(ObjClass::CAR, 0.8f, {100, 100, 200, 180}),
                             found(ObjClass::TRUCK, 0.6f, {102, 100, 202, 180}),    // the same one
                             found(ObjClass::CAR, 0.7f, {170, 100, 270, 180}),      // its neighbour, partly behind it
                             found(ObjClass::PERSON, 0.5f, {100, 100, 200, 180})};  // another kind of thing
    yolox::suppress(d);
    CHECK(d.size() == 3);
    CHECK(d[0].cls == ObjClass::CAR && d[1].cls == ObjClass::CAR && d[2].cls == ObjClass::PERSON);
    NEAR(d[0].box.x0, (100 * 0.8 + 102 * 0.6) / 1.4, 1e-3);                         // close boxes are averaged
    NEAR(d[1].box.x0, 170, 1e-3);
    std::vector<Detection> none;
    yolox::suppress(none);
    CHECK(none.empty());
}

void merging() {
    const Part part{400, 300, 400, 400};
    std::vector<Detection> whole{found(ObjClass::CAR, 0.5f, {500, 400, 540, 430}),          // also in the crop
                                 found(ObjClass::TRUCK, 0.9f, {700, 350, 900, 520}),        // cut by the crop's edge
                                 found(ObjClass::CAR, 0.8f, {50, 400, 200, 500})};          // outside
    std::vector<Detection> crop{found(ObjClass::CAR, 0.8f, {502, 401, 541, 431}, true),
                                found(ObjClass::CAR, 0.7f, {703, 352, 799, 518}, true),     // the visible part of the truck
                                found(ObjClass::CAR, 0.6f, {600, 410, 615, 421}, true)};    // too small for the whole picture
    yolox::merge(whole, crop, part, 1.0f, 1200, 900);
    CHECK(whole.size() == 4);
    auto count = [&](float x) {
        return std::count_if(whole.begin(), whole.end(), [x](const Detection& d) { return d.box.x0 < x && d.box.x1 > x; });
    };
    CHECK(count(520) == 1 && count(750) == 1 && count(607) == 1 && count(100) == 1);
    CHECK(whole[0].from_crop);
    NEAR(whole[0].box.x0, 502, 1e-3);                 // the sharper look measures better
    NEAR(whole[0].score, 0.8, 1e-6);
    CHECK(whole[1].cls == ObjClass::TRUCK && !whole[1].from_crop);
    NEAR(whole[1].box.x1, 900, 1e-3);

    // A car right in front reaches below the enlarged view, which shows it shorter than it is. Large networks
    // even disagree so much that it would become two cars. One further ahead is measured there.
    for (const float end : {523.0f, 497.0f}) {
        std::vector<Detection> ahead{found(ObjClass::CAR, 0.9f, {378, 353, 772, 635}), found(ObjClass::CAR, 0.6f, {600, 340, 640, 370})};
        const std::vector<Detection> cut{found(ObjClass::CAR, 0.92f, {390, 345, 728, end}, true), found(ObjClass::CAR, 0.7f, {601, 341, 641, 371}, true)};
        yolox::merge(ahead, cut, {373, 246, 418, 306}, 0.87f, 1164, 874);
        CHECK(ahead.size() == 2 && !ahead[0].from_crop && ahead[0].box.y1 == 635 && ahead[1].from_crop);
    }
    // Close to the lower edge the network already places the end too high.
    std::vector<Detection> close{found(ObjClass::CAR, 0.9f, {472, 358, 701, 540})};
    yolox::merge(close, {found(ObjClass::CAR, 0.92f, {477, 355, 697, 520}, true)}, {373, 246, 418, 306}, 0.87f, 1164, 874);
    CHECK(close.size() == 1 && close[0].box.y1 == 540);

    // Where the crop ends with the picture nothing is cut.
    std::vector<Detection> edge{found(ObjClass::CAR, 0.8f, {1100, 400, 1199, 500}, true)}, empty;
    yolox::merge(empty, edge, {800, 300, 400, 400}, 1.0f, 1200, 900);
    CHECK(empty.size() == 1);
}

void finishing() {
    const Part all{0, 0, 1200, 900};
    std::vector<Detection> d{found(ObjClass::CAR, 0.9f, {-20, 400, 150, 560}), found(ObjClass::CAR, 0.8f, {500, 400, 600, 480}),
                             found(ObjClass::CAR, 0.7f, {100, 640, 1100, 899}),              // own bonnet
                             found(ObjClass::CAR, 0.6f, {4, 90, 1196, 890}),                 // everything
                             found(ObjClass::TRUCK, 0.85f, {300, 100, 900, 880})};           // lorry right in front of us
    yolox::finish(d, all, 1200, 900);
    CHECK(d.size() == 3);
    CHECK(d[0].truncated && d[0].box.x0 == -0.5f);
    CHECK(d[1].cls == ObjClass::TRUCK && !d[1].truncated);
    CHECK(!d[2].truncated);

    // A bridge behind the car makes a second, larger box above the same spot of the
    // road. A lorry behind the car stands further away and stays.
    std::vector<Detection> spot{found(ObjClass::CAR, 0.7f, {500, 400, 540, 432}), found(ObjClass::TRUCK, 0.5f, {490, 360, 541, 433}),
                                found(ObjClass::TRUCK, 0.6f, {480, 340, 560, 424}), found(ObjClass::PERSON, 0.6f, {510, 390, 520, 432})};
    yolox::finish(spot, all, 1200, 900);
    CHECK(spot.size() == 3);
    for (const Detection& o : spot) CHECK(o.score != 0.5f);

    // Analysed as a band: objects end at its edge, inside the picture.
    std::vector<Detection> band{found(ObjClass::CAR, 0.9f, {300, 300, 700, 599})};
    yolox::finish(band, {0, 200, 1200, 400}, 1200, 1000);
    CHECK(band.size() == 1 && band[0].truncated);
    // The own bonnet too, as large networks see it.
    std::vector<Detection> bonnet{found(ObjClass::CAR, 0.64f, {10, 621, 906, 780}), found(ObjClass::CAR, 0.9f, {200, 380, 900, 785})};
    yolox::finish(bonnet, {0, 88, 1164, 698}, 1164, 874);
    CHECK(bonnet.size() == 1 && bonnet[0].score == 0.9f);

    // A rider and the bicycle are one, a passer-by is not.
    std::vector<Detection> r{found(ObjClass::BICYCLE, 0.6f, {500, 460, 540, 540}), found(ObjClass::PERSON, 0.8f, {502, 400, 538, 515}),
                             found(ObjClass::PERSON, 0.7f, {600, 400, 640, 540})};
    yolox::finish(r, all, 1200, 900);
    CHECK(r.size() == 2);
    CHECK(r[0].cls == ObjClass::BICYCLE && r[1].cls == ObjClass::PERSON);
    NEAR(r[0].box.y0, 400, 1e-3);
    NEAR(r[0].box.y1, 540, 1e-3);
    NEAR(r[1].box.x0, 600, 1e-3);
}

void views() {
    Part p = yolox::wholeView(1280, 960, 416, 416, 480);
    CHECK(p.x == 0 && p.y == 0 && p.width == 1280 && p.height == 960);
    p = yolox::wholeView(960, 1280, 480, 352, 500);          // phone upright: a band around the horizon
    CHECK(p.width == 960 && p.height == 704 && p.y == 500 - 352);
    p = yolox::wholeView(960, 1280, 480, 352, 1250);
    CHECK(p.y == 1280 - 704);
    p = yolox::enlargedView({400, 400, 600, 500}, 1280, 960, 480, 352);
    NEAR(static_cast<double>(p.width) / p.height, 480.0 / 352, 0.02);
    CHECK(p.x == 400 && p.width == 200 && p.y + p.height / 2 >= 449 && p.y + p.height / 2 <= 451);
    p = yolox::enlargedView({1200, 0, 1280, 60}, 1280, 960, 416, 416);
    CHECK(p.x + p.width == 1280 && p.y == 0 && p.width == 80);
}

} // namespace

int main() {
    decoding();
    suppression();
    merging();
    finishing();
    views();
    return REPORT();
}
