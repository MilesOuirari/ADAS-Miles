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

/// "ZONE" below the ring of an end is often taken for a plate. Only a plate that was read well makes an end void.
void plateBelowAnEnd() {
    struct Case { std::array<float, PLATE_COUNT> plate; Plate seen; };
    const Case cases[] = {{{0.2f, 0.1f, 0.4f, 0.1f, 0.2f}, PLATE_NONE},
                          {{0.1f, 0.1f, 0.1f, 0.5f, 0.2f}, PLATE_NONE},
                          {{0.0f, 0.0f, 0.3f, 0.0f, 0.7f}, PLATE_NONE},
                          {{0.1f, 0.1f, 0.7f, 0.1f, 0.0f}, PLATE_OTHERS},
                          {{0.0f, 0.1f, 0.1f, 0.8f, 0.0f}, PLATE_TIME}};
    for (const Case& c : cases) for (const int kmh : {-1, 30}) {
        Drive d;
        SignTracker tracker;
        std::vector<PassedSign> all;
        d.run({Board{60, 4.5f, 2.4f, 0.6f, kmh}}, [&](const Spot& car, const std::vector<Disc>& discs, std::vector<Reading> readings) {
            for (Reading& r : readings) r.plate = c.plate;
            for (const auto& p : tracker.update(d.cam, d.pose, 0, car, discs, readings)) all.push_back(p);
        });
        CHECK(all.size() == 1 && all[0].sure && all[0].kmh == kmh);
        if (all.empty()) continue;
        CHECK(all[0].plate_sure == (kmh < 0 || c.seen != PLATE_NONE));       // a limit with an unknown plate stays in doubt
        if (all[0].plate_sure) CHECK(all[0].plate == c.seen);
    }
}

Board board(int kmh, float right = 5.0f, float size = 0.7f, float height = 2.0f) {
    return Board{60, right, height, size, kmh, PLATE_NONE, 0, true};
}

void townSigns() {
    for (unsigned seed = 1; seed <= 20; ++seed) {
        for (const int kmh : {50, -1}) {
            Drive d;
            const auto p = d.passed({board(kmh)}, seed);
            CHECK(p.size() == 1);
            if (p.empty()) continue;
            CHECK(p[0].sure && p[0].town && p[0].kmh == kmh && p[0].confidence > 0.9f && p[0].plate == PLATE_NONE && p[0].plate_sure);
            NEAR(p[0].right, 5.0, 0.7);
            NEAR(p[0].height, 2.0, 0.4);
            NEAR(p[0].driven, 60, 4);
        }
    }
    Drive d;
    CHECK(d.passed({board(0)}).empty());                     // a direction sign
    // Right below a limit, both of one size: they must not be mixed up.
    const auto both = d.passed({Board{60, 5.0f, 2.8f, 0.6f, 70}, board(50)});
    CHECK(both.size() == 2);
    for (const PassedSign& s : both) CHECK(s.sure && s.town == (s.kmh == 50));

    // The same if only one of them is found in every picture.
    SignTracker tracker;
    std::vector<PassedSign> turns;
    bool upper = false;
    d.run({Board{60, 5.0f, 2.5f, 0.6f, 70}, board(50)}, [&](const Spot& car, const std::vector<Disc>& discs, const std::vector<Reading>& readings) {
        std::vector<Disc> one;
        std::vector<Reading> its;
        upper = !upper;
        for (size_t i = 0; i < discs.size(); ++i) {
            if (discs[i].board() == upper) continue;
            one.push_back(discs[i]);
            its.push_back(readings[i]);
        }
        for (const auto& p : tracker.update(d.cam, d.pose, 0, car, one, its)) turns.push_back(p);
    });
    CHECK(turns.size() == 2);
    for (const PassedSign& s : turns) CHECK(s.sure && s.town == (s.kmh == 50));

    // Real heights: toys, stickers and advertising next to the real thing.
    for (const float size : {0.6f, 0.75f, 1.0f}) CHECK(anySure(d.passed({board(50, 5, size)})));
    d.first_size = 8;
    CHECK(!anySure(d.passed({board(50, 5, 0.25f)})));
    CHECK(!anySure(d.passed({board(50, 5, 2.2f)})));

    // On a van that drives ahead.
    Drive follow;
    follow.speed = 22;
    follow.seconds = 20;
    CHECK(!anySure(follow.passed({Board{18, 1.5f, 1.5f, 0.7f, 50, PLATE_NONE, 21, true}})));
}

/// From afar every yellow board may be a town sign.
void smallTownSign() {
    Drive d;
    for (const auto& [largest, sure] : {std::pair{18.0f, false}, std::pair{27.0f, true}}) {
        SignTracker tracker;
        std::vector<PassedSign> all;
        d.run({board(50)}, [&](const Spot& car, std::vector<Disc> discs, std::vector<Reading> readings) {
            if (!discs.empty() && discs[0].d > largest) { discs.clear(); readings.clear(); }
            for (const auto& p : tracker.update(d.cam, d.pose, 0, car, discs, readings)) all.push_back(p);
        });
        CHECK(anySure(all) == sure);
    }
}

/// Few pictures, and a speed and a heading that are only roughly right: a town sign is still followed.
void townSignWithPoorMotion() {
    int seen = 0;
    for (unsigned seed = 1; seed <= 40; ++seed) {
        Drive d;
        d.speed = 14;
        d.rate = 1.2f;                                       // a look every 12 m
        d.seconds = 6;
        SignTracker tracker;
        std::vector<PassedSign> all;
        std::mt19937 rng(seed);
        std::normal_distribution<double> error;
        double true_way = 0, way = 0;
        d.run({board(-1, -5)}, [&](Spot car, const std::vector<Disc>& discs, const std::vector<Reading>& readings) {
            way += (car.driven - true_way) * std::max(0.2, 1 + 0.4 * error(rng));
            true_way = car.driven;
            car.x = car.driven = way;
            car.heading += static_cast<float>(0.06 * error(rng));
            for (const auto& p : tracker.update(d.cam, d.pose, 0, car, discs, readings)) all.push_back(p);
        }, seed);
        seen += anySure(all);
    }
    CHECK(seen >= 35);
}

/// While pictures are missing only a sign that means something can be missed.
void followingMeansSomething() {
    const Drive d;
    for (const int kmh : {0, 50, -1}) {
        SignTracker tracker;
        CHECK(!tracker.following());
        tracker.update(d.cam, d.pose, 0, {}, {{800, 400, 25, 0.9f}}, {readingOf(kmh, PLATE_NONE, 0.8f)});
        CHECK(tracker.following() == (kmh != 0));
        tracker.reset();
        CHECK(!tracker.following());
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
    plateBelowAnEnd();
    townSigns();
    smallTownSign();
    townSignWithPoorMotion();
    followingMeansSomething();
    return REPORT();
}
