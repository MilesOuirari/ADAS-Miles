/// SightCheck on drawn roads: weather, light, a covered lens, shaking, odd input.
#include "check.hpp"
#include "miles/road.hpp"
#include "test_sight_changes.hpp"
#include "test_sight_scene.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <limits>
#include <new>
#include <vector>

static long allocations = 0;
void* operator new(size_t n) { ++allocations; if (void* p = std::malloc(n ? n : 1)) return p; throw std::bad_alloc(); }
void  operator delete(void* p) noexcept { std::free(p); }
void  operator delete(void* p, size_t) noexcept { std::free(p); }

using namespace miles;
using scene::Road;

namespace {

EgoMotion driving(float speed) {
    EgoMotion e;
    e.speed = speed;
    e.speed_sigma = 0.2f;
    return e;
}

bool is(const Visibility& v, Sight s, SightReason r) { return v.sight == s && v.reason == r; }

/// One drive at 5 pictures per second.
struct Trip {
    SightCheck check;
    Road       road;
    Image      image;
    float      speed = 20;
    double     t = 1000, every = 0.2;
    Visibility now;

    /// Goes on for `seconds`; `change` works on every picture, `watch` sees every result.
    void go(double seconds, const std::function<void(Image&)>& change = {}, const std::function<void(double, const Visibility&)>& watch = {}) {
        const int n = static_cast<int>(std::lround(seconds / every));
        for (int i = 1; i <= n; ++i) {
            t += every;
            road.way += speed * every;
            scene::draw(road, t, image);
            if (change) change(image);
            now = check.update(image, driving(speed));
            if (watch) watch(i * every, now);
        }
    }
    /// Seconds until the state is reached for good, or -1.
    double until(double seconds, Sight sight, const std::function<void(Image&)>& change = {}) {
        double since = -1;
        go(seconds, change, [&](double at, const Visibility& v) { if (v.sight != sight) since = -1; else if (since < 0) since = at; });
        return since;
    }
    int notGood(double seconds, const std::function<void(Image&)>& change = {}) {
        int n = 0;
        go(seconds, change, [&](double, const Visibility& v) { n += v.sight != Sight::GOOD; });
        return n;
    }
};

void clearRoads() {
    struct Shape { int w, h; double focal; };
    for (const Shape& s : {Shape{640, 480, 500}, Shape{640, 360, 500}, Shape{1280, 720, 1000}, Shape{582, 437, 455}, Shape{360, 640, 500}, Shape{641, 361, 380}})
        for (const double pitch : {-0.17, 0.0, 0.17}) {
            Trip t;
            t.road.width = s.w; t.road.height = s.h; t.road.focal = s.focal; t.road.pitch = pitch;
            t.every = s.w > 700 ? 0.5 : 0.2;
            CHECK(t.notGood(8) == 0);
        }
    for (const float speed : {0.0f, 3.0f, 50.0f}) {
        Trip t;
        t.speed = speed;
        CHECK(t.notGood(12) == 0);
    }
    Trip lonely;
    lonely.road.empty = true;
    CHECK(lonely.notGood(20) == 0);
    Trip grainy;
    unsigned seed = 0;
    CHECK(grainy.notGood(15, [&](Image& i) { change::noise(i, 8, ++seed); }) == 0);
}

void night() {
    Trip lit;
    lit.road.night = lit.road.street_lights = true;
    CHECK(lit.notGood(20) == 0);

    Trip dark;
    dark.road.night = true;
    int blind = 0;
    dark.go(20, {}, [&](double, const Visibility& v) { blind += v.sight == Sight::BLIND || (v.sight != Sight::GOOD && v.reason != SightReason::DARK); });
    CHECK(blind == 0);

    // Without any light of its own the car stands in a dark garage ...
    Trip parked;
    parked.speed = 0;
    const auto black = [](Image& i) { std::fill(i.gray.begin(), i.gray.end(), uint8_t(2)); };
    parked.go(10, black);
    CHECK(is(parked.now, Sight::BLIND, SightReason::DARK));
    // ... but nobody drives like that: something covers the lens.
    Trip covered;
    covered.go(10, black);
    CHECK(is(covered.now, Sight::BLIND, SightReason::COVERED));
}

/// The camera needs a moment to get used to the new light.
void tunnelsAndBridges() {
    Trip t;
    int bad = 0;
    const auto look = [&](double, const Visibility& v) { bad += v.sight != Sight::GOOD; };
    for (int round = 0; round < 2; ++round) {
        t.go(6, {}, look);
        t.go(0.6, [](Image& i) { change::darken(i, 0.12); }, look);        // Bridge
        t.go(5, {}, look);
        t.road.tunnel = true;
        t.go(1.2, [](Image& i) { change::darken(i, 0.08); }, look);
        t.go(10, {}, look);
        t.road.tunnel = false;
        t.go(1.2, [](Image& i) { change::eachPixel(i, [](int, int, double p) { return 4 * p + 60; }); }, look);
    }
    CHECK(bad == 0);
}

void fog() {
    const auto thick = [](double visibility) { return [visibility](Image& i) { change::fog(i, visibility, 200); }; };
    CameraPose pose;
    pose.valid = true;
    Trip t;
    t.check.setPose(pose);
    t.go(5);
    const double noticed = t.until(20, Sight::REDUCED, thick(90));
    CHECK(noticed > 1.5 && noticed < 6);
    CHECK(is(t.now, Sight::REDUCED, SightReason::LOW_CONTRAST));
    const double blind = t.until(20, Sight::BLIND, thick(20));
    CHECK(blind > 1.5 && blind < 8);
    CHECK(is(t.now, Sight::BLIND, SightReason::LOW_CONTRAST));
    const double back = t.until(15, Sight::GOOD);
    CHECK(back > 2.5 && back < 7);
    std::printf("fog: noticed after %.1f s, blind after %.1f s, clear again after %.1f s\n", noticed, blind, back);

    Trip unknown;                                       // Without a pose it takes more
    unknown.go(10, thick(25));
    CHECK(unknown.now.sight != Sight::GOOD && unknown.now.reason == SightReason::LOW_CONTRAST);

    Trip hazy;
    CHECK(hazy.notGood(20, thick(1500)) == 0);

    // Camera tilted down: only the pose tells that the clear part of the picture is not the horizon.
    Trip tilted;
    tilted.road.pitch = 0.24;
    pose.pitch = 0.24f;
    tilted.check.setPose(pose);
    CHECK(tilted.notGood(10) == 0);
    tilted.go(10, [](Image& i) { change::fog(i, 60, 200, 0.5 - 500 * std::tan(0.24) / 360); });
    CHECK(tilted.now.sight != Sight::GOOD && tilted.now.reason == SightReason::LOW_CONTRAST);
}

void dirtyGlass() {
    Trip t;
    t.go(10, [](Image& i) { change::blur(i, 5); });
    CHECK(t.now.sight != Sight::GOOD && t.now.reason == SightReason::LOW_CONTRAST);
    Trip soft;
    CHECK(soft.notGood(10, [](Image& i) { change::blur(i, 1); }) == 0);
}

void lowSun() {
    Trip t;
    t.go(5);
    t.go(10, [](Image& i) { change::sun(i, 0.5, 0.42, 2.2); });
    CHECK(t.now.sight != Sight::GOOD && t.now.reason == SightReason::GLARE);
    t.go(10, [](Image& i) { std::fill(i.gray.begin(), i.gray.end(), uint8_t(255)); });
    CHECK(is(t.now, Sight::BLIND, SightReason::GLARE));
    CHECK(t.until(10, Sight::GOOD) > 0);
    Trip high;                                          // At noon it stands above the trees
    CHECK(high.notGood(10, [](Image& i) { change::sun(i, 0.8, 0.05, 0.4); }) == 0);
}

void coveredLens() {
    for (const double brightness : {15.0, 60.0, 130.0}) {
        Trip t;
        t.go(5);
        unsigned seed = 0;
        const double blind = t.until(10, Sight::BLIND, [&](Image& i) {
            std::fill(i.gray.begin(), i.gray.end(), change::level(brightness));
            change::noise(i, 3, ++seed);
        });
        CHECK(blind > 1.5 && blind < 6);
        CHECK(is(t.now, Sight::BLIND, SightReason::COVERED));
        CHECK(t.until(10, Sight::GOOD) > 2.5);
    }
    CameraPose level;
    level.valid = true;
    const auto finger = [](Image& i) { change::cover(i, 0.45, 0.55, 0.2, 50); };
    Trip t;
    t.check.setPose(level);
    t.go(5);
    const double noticed = t.until(20, Sight::REDUCED, finger);
    CHECK(noticed > 3 && noticed < 10);
    CHECK(is(t.now, Sight::REDUCED, SightReason::COVERED));
    CHECK(t.until(10, Sight::GOOD) > 0);
    t.go(15, [](Image& i) { change::cover(i, 0.5, 0.5, 0.42, 50); });
    CHECK(is(t.now, Sight::BLIND, SightReason::COVERED));

    Trip queue;                                         // The back of a lorry is empty as well, but only while standing
    queue.check.setPose(level);
    queue.speed = 0;
    CHECK(queue.notGood(30, finger) == 0);
}

/// The phone lies on the seat, or the camera delivers the same picture again and again.
void sameSceneWhileDriving() {
    const auto run = [](float speed, double visibility) {
        SightCheck check;
        Image im;
        scene::draw(Road{}, 0, im);
        change::fog(im, visibility, 200);
        double covered = -1;
        for (int i = 1; i <= 200; ++i) {
            im.t = 0.1 * i;
            if (check.update(im, driving(speed)).reason == SightReason::COVERED && covered < 0) covered = im.t;
        }
        return covered;
    };
    const double after = run(20, 1e6);
    CHECK(after > 5 && after < 11);
    CHECK(run(0, 1e6) < 0);
    CHECK(run(20, 60) < 0);                             // In fog every picture looks like the last one
}

void shaking() {
    const auto trip = [](double degrees) {
        Trip t;
        t.every = 0.05;
        t.go(3);
        const double pixels = t.road.focal * degrees * 3.14159 / 180;
        int i = 0;
        t.go(8, [&](Image& im) { ++i; change::move(im, 0, static_cast<int>(std::lround(pixels * std::sin(2.4 * i)))); });
        return t.now;
    };
    CHECK(trip(0.3).sight == Sight::GOOD);
    CHECK(is(trip(1.5), Sight::REDUCED, SightReason::SHAKING));
    CHECK(is(trip(4.0), Sight::BLIND, SightReason::SHAKING));

    Trip bend;                                          // 40 degrees per second, as at a crossing
    bend.every = 0.05;
    double x = 0;
    CHECK(bend.notGood(4, [&](Image& im) { x += 500 * 0.035; change::move(im, static_cast<int>(x) % 200, 0); }) == 0);
}

void patience() {
    const auto black = [](Image& i) { std::fill(i.gray.begin(), i.gray.end(), uint8_t(0)); };
    Trip wiper;                                         // Short is not worth a word
    int bad = 0;
    for (int i = 0; i < 10; ++i) {
        bad += wiper.notGood(0.8, black);
        bad += wiper.notGood(2.5);
    }
    CHECK(bad == 0);

    Trip t;                                             // And the state does not flicker
    t.go(10, black);
    int changes = 0;
    Visibility was = t.now;
    for (int i = 0; i < 10; ++i) {
        const auto count = [&](double, const Visibility& v) { changes += v.sight != was.sight; was = v; };
        t.go(1, {}, count);
        t.go(1, black, count);
    }
    CHECK(changes <= 1);
    CHECK(t.now.sight != Sight::GOOD);
    int reasons = 0;                                    // Nor does the reason
    for (int i = 0; i < 20; ++i) {
        const uint8_t level = i % 2 ? 255 : 0;
        t.go(0.6, [level](Image& im) { std::fill(im.gray.begin(), im.gray.end(), level); },
             [&](double, const Visibility& v) { reasons += v.reason != was.reason; was = v; });
    }
    CHECK(reasons <= 2);
    t.check.reset();
    t.go(0.1);
    CHECK(is(t.now, Sight::GOOD, SightReason::NONE));
}

void oddInput() {
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    SightCheck check;
    Image good, bad;
    scene::draw(Road{}, 1, good);
    CHECK(check.update(bad, {}).sight == Sight::GOOD);          // One missing picture means nothing yet
    for (int i = 0; i < 40; ++i) { bad.t = 2 + 0.1 * i; check.update(bad, driving(20)); }
    CHECK(check.update(bad, driving(20)).sight == Sight::BLIND);
    bad = good;
    bad.gray.resize(bad.gray.size() / 2);
    bad.t = 6.5;
    CHECK(check.update(bad, driving(20)).sight == Sight::BLIND);
    double t = 7;
    for (int i = 0; i < 60; ++i) { good.t = t += 0.1; check.update(good, driving(1)); }
    CHECK(check.update(good, driving(1)).sight == Sight::GOOD);

    // Time stamps: repeated, not a number, set back, hours later.
    good.t = std::numeric_limits<double>::quiet_NaN();
    CHECK(check.update(good, driving(1)).sight == Sight::GOOD);
    for (const double jump : {0.0, -1000.0, 40000.0, -1e9, 1e15}) {
        good.t = t += jump;
        CHECK(check.update(good, driving(1)).sight == Sight::GOOD);
    }
    // After a jump back it still notices.
    t = 5;
    Image black = good;
    std::fill(black.gray.begin(), black.gray.end(), uint8_t(0));
    for (int i = 0; i < 40; ++i) { black.t = t += 0.1; check.update(black, driving(20)); }
    CHECK(is(check.update(black, driving(20)), Sight::BLIND, SightReason::COVERED));

    // Unknown or impossible motion, pose and focal length; sizes that change.
    for (const EgoMotion& e : {EgoMotion{}, driving(nan), driving(inf), driving(-5)}) {
        SightCheck fresh;
        CameraPose pose;
        pose.valid = true;
        pose.pitch = e.speed == inf ? nan : 1.5f;
        Visibility v;
        for (int i = 0; i < 40; ++i) {
            Road r;
            r.way = 2 * i;
            r.width = 320 + 7 * (i % 5);
            r.height = i % 3 ? 240 : 401;
            if (i == 20) fresh.setPose(pose);
            Image im;
            scene::draw(r, 0.1 * i, im);
            if (i % 7 == 0) im.cam.fx = im.cam.fy = i % 2 ? 0 : nan;
            v = fresh.update(im, e);
            if (i == 19) CHECK(v.sight == Sight::GOOD);
        }
        CHECK(v.reason != SightReason::SHAKING);
    }
    for (const auto& [w, h] : {std::pair{1, 1}, std::pair{64, 64}, std::pair{65, 5000}, std::pair{4000, 64}, std::pair{63, 640}}) {
        SightCheck fresh;
        Image im;
        im.cam = {w, h, 500, 500, 0, 0};
        im.gray.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 90);
        for (int i = 0; i < 40; ++i) { im.t = 0.1 * i; fresh.update(im, driving(20)); }
        im.t = 5;
        CHECK(fresh.update(im, driving(20)).sight == Sight::BLIND);
    }
}

void cost() {
    for (const int width : {640, 1280}) {
        std::vector<Image> pictures(20);
        for (size_t i = 0; i < pictures.size(); ++i) {
            Road r;
            r.width = width;
            r.height = width * 3 / 4;
            r.focal = width * 0.8;
            r.way = 2.0 * static_cast<double>(i);
            scene::draw(r, 0.1 * static_cast<double>(i), pictures[i]);
        }
        SightCheck check;
        std::vector<double> times;
        const long before = allocations;
        long during = 0;
        for (int i = 0; i < 200; ++i) {
            Image& im = pictures[static_cast<size_t>(i) % pictures.size()];
            im.t = 0.1 * i;
            const long a = allocations;
            const auto start = std::chrono::steady_clock::now();
            check.update(im, driving(20));
            const auto end = std::chrono::steady_clock::now();
            during += allocations - a;
            times.push_back(std::chrono::duration<double, std::milli>(end - start).count());
        }
        CHECK(allocations > before);                    // The counter works
        CHECK(during == 0);
        std::sort(times.begin(), times.end());
        std::printf("%d x %d: %.2f ms per picture, fastest %.2f\n", width, width * 3 / 4, times[times.size() / 2], times.front());
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        CHECK(times[times.size() / 4] < 2);
#endif
    }
}

} // namespace

int main() {
    clearRoads();
    night();
    tunnelsAndBridges();
    fog();
    dirtyGlass();
    lowSun();
    coveredLens();
    sameSceneWhileDriving();
    shaking();
    patience();
    oddInput();
    cost();
    return REPORT();
}
