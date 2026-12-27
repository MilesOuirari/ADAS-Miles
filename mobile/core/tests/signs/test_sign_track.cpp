#include "check.hpp"
#include "pass.hpp"
#include <algorithm>

using namespace miles;

namespace {

void signBesideTheRoad() {
    for (unsigned seed = 1; seed <= 20; ++seed) {
        Drive d;
        const auto p = d.passed({Board{60, 4.5f, 2.4f, 0.6f, 50}}, seed);
        CHECK(p.size() == 1);
        if (p.empty()) continue;
        CHECK(p[0].kmh == 50);
        CHECK(p[0].plate == PLATE_NONE && p[0].plate_sure);
        CHECK(p[0].confidence > 0.9f);
        NEAR(p[0].right, 4.5, 0.6);
        NEAR(p[0].height, 2.4, 0.4);
        NEAR(p[0].driven, 60, 4);
    }
}

void slowPicturesAndBends() {
    Drive slow;                               // 3 pictures per second at 100 km/h: a look every 9 m
    slow.speed = 27.8f;
    slow.rate = 3;
    slow.seconds = 4;
    CHECK(slow.passed({Board{70, 5.5f, 2.6f, 0.75f, 100}}).size() == 1);

    Drive bend;                               // radius 150 m
    bend.speed = 15;
    bend.yaw_rate = 0.1f;
    bend.seconds = 6;
    const float way = 60, angle = way / 150;
    const Board on_bend{150 * std::sin(angle) - 4 * std::sin(angle), 150 * (1 - std::cos(angle)) + 4 * std::cos(angle), 2.4f, 0.6f, 70};
    const auto p = bend.passed({on_bend});
    CHECK(p.size() == 1);
    if (!p.empty()) NEAR(p[0].right, 4.0, 0.8);
}

void severalSignsAtOnce() {
    Drive d;
    const auto p = d.passed({Board{60, 4.5f, 2.8f, 0.6f, 80}, Board{60, 4.5f, 2.1f, 0.6f, 0}, Board{62, -4.0f, 2.8f, 0.6f, 80},
                             Board{85, 4.5f, 2.4f, 0.6f, 60, PLATE_WET}});
    CHECK(p.size() == 3);                     // the 0 is a sign for something else
    CHECK(std::count_if(p.begin(), p.end(), [](const PassedSign& s) { return s.kmh == 80; }) == 2);
    CHECK(std::count_if(p.begin(), p.end(), [](const PassedSign& s) { return s.kmh == 60 && s.plate == PLATE_WET; }) == 1);
}

bool anySure(const std::vector<PassedSign>& signs) {
    return std::any_of(signs.begin(), signs.end(), [](const PassedSign& s) { return s.sure; });
}

void lorries() {
    // Sticker on a lorry ahead that drives as fast as we do: never passed.
    Drive follow;
    follow.speed = 22;
    follow.seconds = 20;
    for (unsigned seed = 1; seed <= 20; ++seed) CHECK(!anySure(follow.passed({Board{12, 0.8f, 1.2f, 0.2f, 80, PLATE_NONE, 22}}, seed)));

    // Overtaken slowly: grows, but far too slowly for something that stands still.
    Drive overtake;
    overtake.speed = 27;
    overtake.seconds = 15;
    for (unsigned seed = 1; seed <= 20; ++seed) CHECK(!anySure(overtake.passed({Board{25, 3.5f, 1.3f, 0.2f, 80, PLATE_NONE, 24}}, seed)));

    // Overtaken quickly: looks like a standing sign, but at a height no sign has.
    overtake.speed = 36;
    overtake.seconds = 4;
    for (const auto& p : overtake.passed({Board{25, 3.5f, 1.0f, 0.2f, 80, PLATE_NONE, 22}})) CHECK(p.height < 1.0f);
}

void notEnough() {
    Drive d;
    d.first_size = 11;
    SignTracker tracker;
    // One look only, then the view is blocked.
    int n = 0;
    size_t passed = 0, hints = 0;
    const auto count = [&](const std::vector<PassedSign>& signs) {
        for (const PassedSign& s : signs) ++(s.sure ? passed : hints);
    };
    d.run({Board{}}, [&](const Spot& car, std::vector<Disc> discs, std::vector<Reading> readings) {
        if (!discs.empty() && ++n > 1) { discs.clear(); readings.clear(); }
        count(tracker.update(d.cam, d.pose, 0, car, discs, readings));
    });
    CHECK(n > 5);
    CHECK(passed == 0 && hints == 0);

    // Sightings that contradict each other.
    n = 0;
    tracker.reset();
    d.run({Board{}}, [&](const Spot& car, const std::vector<Disc>& discs, std::vector<Reading> readings) {
        for (Reading& r : readings) r = readingOf(++n % 2 ? 50 : 60, PLATE_NONE);
        count(tracker.update(d.cam, d.pose, 0, car, discs, readings));
    });
    CHECK(passed == 0 && hints == 1);

    // Seen only within a range of sizes.
    const auto between = [&](int kmh, float smallest, float largest) {
        passed = hints = 0;
        tracker.reset();
        d.run({Board{60, 4.5f, 2.4f, 0.6f, kmh}}, [&](const Spot& car, std::vector<Disc> discs, std::vector<Reading> readings) {
            if (!discs.empty() && (discs[0].d < smallest || discs[0].d > largest)) { discs.clear(); readings.clear(); }
            count(tracker.update(d.cam, d.pose, 0, car, discs, readings));
        });
    };
    between(50, 0, 22);                                      // from afar: enough for a limit,
    CHECK(passed == 1);
    between(-1, 0, 22);                                      // not for an end sign
    CHECK(passed == 0 && hints == 1);
    between(50, 0, 18);
    CHECK(passed == 0 && hints == 1);
    between(50, 14, 15.3f);                                  // did not grow: may be anything that drives ahead
    CHECK(passed == 0 && hints == 0);

    // Standing in front of a sign for a minute must not count as many sightings.
    passed = 0;
    tracker.reset();
    const RoadView view{d.cam, d.pose, 0};
    float u = 0, v = 0;
    view.toPixel(20, 4, 2.4f, u, v);
    Spot car;
    for (int i = 0; i < 600; ++i) count(tracker.update(d.cam, d.pose, 0, car, {{u, v, 28, 0.9f}}, {readingOf(30, PLATE_NONE)}));
    for (int i = 0; i < 30; ++i) { car.x += 1; car.driven += 1; count(tracker.update(d.cam, d.pose, 0, car, {}, {})); }
    CHECK(passed == 0);
}

void waitingInFrontOfASign() {
    // It is misread from afar, again and again while the car stands, and read well on the way.
    Drive d;
    SignTracker tracker;
    std::vector<PassedSign> all;
    int n = 0;
    d.run({Board{}}, [&](const Spot& car, const std::vector<Disc>& discs, const std::vector<Reading>& readings) {
        if (discs.empty()) return;
        for (int i = 0; n == 0 && i < 300; ++i) tracker.update(d.cam, d.pose, 0, car, discs, {readingOf(60, PLATE_NONE)});
        ++n;
        for (const auto& p : tracker.update(d.cam, d.pose, 0, car, discs, readings)) all.push_back(p);
    });
    Spot far;
    far.driven = far.x = 70;
    for (const auto& p : tracker.update(d.cam, d.pose, 0, far, {}, {})) all.push_back(p);
    CHECK(all.size() == 1);
    CHECK(!all.empty() && all[0].sure && all[0].kmh == 50);
}

void oneGoodLook() {
    Drive d;
    SignTracker tracker;
    std::vector<PassedSign> all;
    int n = 0;
    d.run({Board{}}, [&](const Spot& car, std::vector<Disc> discs, std::vector<Reading> readings) {
        ++n;
        if (n == 12) readings = {readingOf(60, PLATE_NONE)};
        else if (n != 22) { discs.clear(); readings.clear(); }
        for (const auto& p : tracker.update(d.cam, d.pose, 0, car, discs, readings)) all.push_back(p);
    });
    CHECK(all.size() == 1);
    CHECK(!all.empty() && !all[0].sure && all[0].kmh == 50 && all[0].confidence > 0.7f);
}

void uncertainPlate() {
    struct Case { std::array<float, PLATE_COUNT> plate; bool sure; };
    const Case cases[] = {{{0.3f, 0.35f, 0.05f, 0.3f, 0.0f}, false},     // nothing fits well
                          {{0.7f, 0.0f, 0.1f, 0.0f, 0.2f}, true},        // rather no plate at all
                          {{0.0f, 0.2f, 0.1f, 0.05f, 0.65f}, true},      // text that does not matter
                          {{0.0f, 0.0f, 0.3f, 0.0f, 0.7f}, false}};      // or is it "exit"?
    for (const Case& c : cases) {
        Drive d;
        SignTracker tracker;
        std::vector<PassedSign> all;
        d.run({Board{}}, [&](const Spot& car, const std::vector<Disc>& discs, std::vector<Reading> readings) {
            for (Reading& r : readings) r.plate = c.plate;
            for (const auto& p : tracker.update(d.cam, d.pose, 0, car, discs, readings)) all.push_back(p);
        });
        CHECK(all.size() == 1);
        CHECK(!all.empty() && all[0].plate_sure == c.sure);
    }
}

} // namespace

int main() {
    signBesideTheRoad();
    slowPicturesAndBends();
    severalSignsAtOnce();
    lorries();
    notEnough();
    waitingInFrontOfASign();
    oneGoodLook();
    uncertainPlate();
    return REPORT();
}
