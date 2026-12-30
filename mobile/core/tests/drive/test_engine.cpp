/// The engine with stand-ins for all other parts: order of work, times, failures and threads.

#include "check.hpp"
#include "fakes.hpp"
#include "../../src/drive/scene_worker.hpp"
#include "miles/engine.hpp"
#include "miles/trip.hpp"
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <functional>
#include <unistd.h>

using namespace miles;

namespace {

/// Gray camera picture with its buffer.
struct Camera {
    int w, h;
    std::vector<uint8_t> buffer;
    explicit Camera(int width = 640, int height = 480) : w(width), h(height), buffer(static_cast<size_t>(width * height * 3 / 2), 128) {}
    Picture at(Time t) const {
        Picture p;
        p.t = t;
        p.cam = {w, h, 0.8f * static_cast<float>(w), 0.8f * static_cast<float>(w), static_cast<float>(w) / 2 - 0.5f, static_cast<float>(h) / 2 - 0.5f};
        p.width = w; p.height = h;
        p.y = buffer.data();
        p.u = p.y + w * h;
        p.v = p.u + w * h / 4;
        p.y_stride = w; p.uv_stride = w / 2;
        return p;
    }
};

EngineConfig config(const char* detector = "good", const char* signs = "") {
    EngineConfig c;
    c.detector_model = detector;
    c.sign_model = signs;
    return c;
}
GpsFix fix(Time t, float speed) { GpsFix g; g.t = t; g.lat = 48; g.lon = 11; g.speed = speed; g.has_speed = true; g.accuracy = 4; return g; }

/// Runs sensors, pictures and one display in the right order, on one thread.
struct Bench {
    Engine engine;
    Camera camera;
    Time   t = 1000;
    float  speed = 20;
    double late = 0;                                      ///< From the exposure of a picture to its result [s]
    bool   sensors = true, pictures = true, display = true;
    LiveState s;
    void run(double seconds, double picture_step = 0.1) {
        const int n = static_cast<int>(seconds * 100 + 0.5), every = static_cast<int>(picture_step * 100 + 0.5);
        for (int i = 0; i < n; ++i) {
            t += 0.01;
            if (sensors) engine.imu(t, {0, 0, -9.8f}, {});
            if (sensors && i % 100 == 0) engine.gps(fix(t, speed));
            if (pictures && i % every == 0) engine.picture(camera.at(t - late));
            if (display && i % 3 == 0) engine.stateAt(t, s);
        }
    }
};

EngineConfig street(bool waits = true) {
    EngineConfig c = config();
    c.scene_model = "scene";
    c.step_by_step = waits;
    return c;
}

/// Clock of the phone, as the engine reads it.
double now() {
    timespec t{};
    clock_gettime(CLOCK_BOOTTIME, &t);
    return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
}

void joinsEverything() {
    fake::clear();
    fake::limit = 100;
    Bench b;
    LiveState s;
    CHECK(!b.engine.stateAt(1000, s));                    // not started
    CHECK(b.engine.start(config("good", "signs")));
    CHECK(!b.engine.stateAt(1000, s));                    // nothing known yet
    b.run(3);
    CHECK(b.engine.stateAt(b.t, s));
    CHECK(!s.demo && s.t == b.t);
    NEAR(s.ego.speed, 20, 1e-4);
    CHECK(s.pose.valid && s.lanes.valid && s.view.sight == Sight::GOOD);
    CHECK(s.tracks.size() == 2 && s.lead() && s.lead()->id == 1);
    NEAR(s.headway, 2, 0.01);
    CHECK(s.limit.kmh == 100 && s.limit.distance >= 0);
    NEAR(s.perf.vision_fps, 10, 0.1);
    CHECK(s.perf.latency_ms > 0 && s.perf.latency_ms < 1000 && s.perf.tier == 1);
    CHECK(fake::looks == 30);
    b.run(4, 0.2);
    NEAR(b.s.perf.vision_fps, 5, 0.1);                    // of the last two seconds
    CHECK(!b.engine.stateAt(std::nan(""), s));
}

void movesOnBetweenPictures() {
    fake::clear();
    fake::gap = 30; fake::closing = 5;
    Bench b;
    b.engine.start(config());
    b.run(2);
    const Time t = b.t += 0.1;
    b.engine.picture(b.camera.at(t));
    LiveState s;
    b.engine.stateAt(t, s);
    NEAR(s.lead()->x, 30, 1e-3);
    const float line = s.lanes.left.c0;
    b.engine.stateAt(t + 0.1, s);
    NEAR(s.lead()->x, 29.5, 1e-3);
    NEAR(s.lead()->unseen, 0.1, 1e-3);
    NEAR(s.lead()->ttc, 5.9, 0.01);
    NEAR(s.lanes.left.c0 - line, 0.02, 1e-4);             // 2 m further on a line that turns by 1 %
    CHECK(s.tracks[0].id == 2 && s.tracks[0].x < s.tracks[1].x);      // sorted again: the fast one is nearer now
    CHECK(s.lead()->reliable);
    b.engine.stateAt(t + 0.7, s);
    CHECK(s.lead() && !s.lead()->reliable);               // too old for a number
    // Time does not run backwards for a second screen that is a little late.
    b.engine.stateAt(t + 0.65, s);
    NEAR(s.t, t + 0.7, 1e-9);
    // Boxes belong to the original picture, also when it was reduced for the analysis.
    Bench big;
    big.camera = Camera(2560, 1440);
    big.engine.start(config());
    big.run(0.3);
    CHECK(fake::picture_width == 1280);
    NEAR(big.s.lead()->box.x0, 200.5, 1e-3); NEAR(big.s.lead()->box.y1, 460.5, 1e-3);
}

/// The camera sits beside the middle of the car: the driver sees lines and road users as seen from the middle.
void linesBelongToTheCar() {
    fake::clear();
    for (const bool running : {false, true}) {            // set before the start, or later in the settings
        Bench b;
        EngineConfig c = config();
        if (!running) c.car.lens_offset = -0.35f;
        b.engine.start(c);
        b.run(1);
        if (running) {
            NEAR(b.s.lanes.left.c0, -1.5, 0.03);
            c.car.lens_offset = -0.35f;
            b.engine.configure(c.car, c.warnings);
            b.run(1);
        }
        b.engine.stateAt(b.t = b.t + 0.01, b.s);
        NEAR(b.s.lanes.left.c0, -1.85, 0.03);
        NEAR(b.s.lanes.right.c0, 1.65, 0.03);
        NEAR(b.s.lanes.width, 3.5, 1e-4);
        NEAR(fake::tracker_line, -1.5, 1e-4);             // which works with what the lens sees
    }
}

/// Two cars that drift over the right border, one of them wide: the warning comes at the border, not at a fixed place.
void widthCountsInTheLane() {
    fake::clear();
    fake::car = false;
    for (const float width : {1.6f, 2.3f}) {
        Bench b;
        EngineConfig c = config();
        c.car.width = width;
        c.warnings.lane_drift = true;
        fake::drift = 0;
        b.speed = 28;
        b.engine.start(c);
        b.run(2);
        float over = 0;
        while (b.s.alert.kind != AlertKind::LANE_DRIFT && over < 2) {
            over += 0.1f * 0.25f;
            fake::drift = over;
            b.run(0.1);
        }
        NEAR(2 - over - width / 2, 0, 0.12);              // from the side of the car to the right border
    }
}

void effortFollowsTier() {
    struct { int tier; float speed; int looks, crops, signs; } cases[] = {
        {0, 20, 25, 0, 13}, {1, 20, 100, 100, 50}, {1, 5, 100, 0, 50}, {2, 5, 100, 100, 100}, {7, 5, 100, 100, 100}, {-3, 20, 25, 0, 13}};
    for (const auto& c : cases) {
        fake::clear();
        Bench b;
        b.speed = c.speed;
        b.engine.start(config("good", "signs"));
        b.engine.setTier(c.tier);
        b.run(1);                                         // until the camera is calibrated
        const int looks = fake::looks, crops = fake::crops, signs = fake::sign_looks, lanes = fake::lane_looks;
        b.run(5, 0.05);
        CHECK(std::abs(fake::looks - looks - c.looks) <= 1);
        CHECK(std::abs(fake::crops - crops - c.crops) <= 1);
        CHECK(std::abs(fake::sign_looks - signs - c.signs) <= 1);
        CHECK(fake::lane_looks - lanes == fake::looks - looks);
        CHECK(b.s.perf.tier == std::clamp(c.tier, 0, 2));
    }
}

/// On a slow phone the calibration gets more pictures than the detector, but only while it needs them.
void learnsQuicklyOnSlowPhones() {
    struct { bool learning; float speed; int tier; double after_look; int looks, lanes; } cases[] = {
        {true, 30, 1, 0.20, 17, 149},     // a look takes 0.2 s, the next follows 0.6 s after it
        {true, 30, 1, 0.05, 200, 200},    // fast phone: nobody waits
        {true, 30, 0, 0.05, 50, 200},     // saving work: five looks per second, but all pictures for the calibration
        {true, 2, 1, 0.20, 50, 50},       // nothing to learn at walking pace
        {false, 30, 1, 0.20, 50, 50}};    // calibrated
    for (const auto& c : cases) {
        fake::clear();
        fake::learning = c.learning;
        Bench b;
        b.speed = c.speed;
        b.pictures = false;
        b.engine.start(config());
        b.engine.setTier(c.tier);
        b.run(1);
        if (!c.learning) { b.pictures = true; b.run(1); b.pictures = false; }
        const int looks = fake::looks, lanes = fake::lane_looks;
        // A camera with 20 pictures per second; those that come during a look are lost.
        Time free = 0;
        for (int i = 0; i < 200; ++i) {
            b.run(0.05);
            if (b.t < free - 1e-6) continue;
            const int before = fake::looks;
            b.engine.picture(b.camera.at(b.t));
            b.engine.stateAt(b.t, b.s);
            if (fake::looks > before) free = b.t + c.after_look;
        }
        if (!(std::abs(fake::looks - looks - c.looks) <= 2 && std::abs(fake::lane_looks - lanes - c.lanes) <= 10))
            std::printf("    %d looks, %d pictures\n", fake::looks - looks, fake::lane_looks - lanes);
        CHECK(std::abs(fake::looks - looks - c.looks) <= 2);
        CHECK(std::abs(fake::lane_looks - lanes - c.lanes) <= 10);
        CHECK(b.s.lead() != nullptr);                     // the car ahead stays in view in between
    }
}

/// Results that come late still warn. If they come too late for that, the driver is told.
void slowPhones() {
    fake::clear();
    fake::gap = 25; fake::closing = 14;
    for (const double late : {0.1, 0.3, 0.4, 0.5}) {
        Bench b;
        b.late = late;
        b.engine.start(config());
        b.run(2, 0.2);
        CHECK(b.s.alert.kind == AlertKind::CLOSING_IN && b.s.alert.level == AlertLevel::CRITICAL);
        CHECK(b.s.view.sight == Sight::GOOD);
    }
    fake::clear();
    const Camera camera;
    Engine engine;
    LiveState s;
    engine.start(config());
    for (const int ms : {750, 30}) {
        fake::detector_ms = ms;
        for (int i = 0; i < 3 || (ms < 100 && i < 20); ++i) { engine.picture(camera.at(now())); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        engine.stateAt(now(), s);
        CHECK(s.tracks.size() == 2);
        CHECK((s.view.sight == Sight::BLIND) == (ms > 600));
    }
}

/// The street around: with its own pace, in the frame of the car, and gone when it means nothing any more.
void looksAround() {
    struct { int tier; float speed; double picture_step; int looks; } paces[] = {
        {2, 20, 0.05, 25}, {1, 20, 0.05, 14}, {0, 20, 0.05, 0}, {1, 0, 0.05, 5}, {1, 20, 0.5, 10}};
    for (const auto& c : paces) {
        fake::clear();
        fake::knows_lights = true;
        Bench b;
        b.speed = c.speed;
        CHECK(b.engine.start(street()));
        b.engine.setTier(c.tier);
        b.run(2);                                         // until the camera is calibrated
        const int looks = fake::scene_looks, updates = fake::map_updates, seen = fake::looks;
        b.run(5, c.picture_step);
        if (std::abs(fake::scene_looks - looks - c.looks) > 1) std::printf("    tier %d: %d looks\n", c.tier, fake::scene_looks - looks);
        CHECK(std::abs(fake::scene_looks - looks - c.looks) <= 1);
        CHECK(fake::map_updates - updates == fake::looks - seen);       // lights and movement of every picture
        CHECK(fake::map_lights == fake::map_updates && fake::map_disorder == 0);
        CHECK(b.s.around && b.s.t - b.s.around->t < 0.6);
    }
    {   // Everything belongs to the middle of the car, though the map works with what the lens sees.
        fake::clear();
        Bench b;
        EngineConfig c = street();
        c.car.lens_offset = -0.35f;
        c.facing_model = "good";
        c.closer_looks = 3;
        b.engine.start(c);
        CHECK(fake::closer == 3);
        b.run(2);
        CHECK(b.s.around && b.s.around->things.size() == 1);
        NEAR(b.s.around->things[0].y, 4.65, 1e-4);
        NEAR(b.s.around->ground->y, -0.35, 1e-4);
        NEAR(fake::map_line, -1.5, 1e-4);
        NEAR(fake::map_y, 0.35, 1e-4);
        CHECK(b.s.cam.width == 640 && b.s.cam.fx == b.camera.at(0).cam.fx);
    }
    {   // Another camera, a new calibration, another drive: nothing of before is left.
        fake::clear();
        Bench b;
        b.engine.start(street());
        b.run(2);
        CHECK(b.s.around);
        b.camera = Camera(480, 640);
        b.run(0.02);
        CHECK(!b.s.around && b.s.cam.width == 480);
        const int resets = fake::map_resets;
        b.run(2);
        CHECK(b.s.around && fake::map_resets == resets + 1);
        NEAR(b.s.around->things[0].x + 20 * static_cast<float>(b.s.around->t - b.t), 30 - 20 * 1.6, 3);        // begun anew
        b.engine.recalibrate();
        b.run(0.12);
        CHECK(!b.s.around);
        b.run(2);
        CHECK(b.s.around);
        b.engine.start(street());                         // the camera has not moved, but the street is another one
        b.run(0.02);
        CHECK(b.s.around && fake::map_resets == resets + 3);
        NEAR(b.s.around->things[0].x, 30, 0.3);
    }
    {   // Switched off, and on again.
        fake::clear();
        Bench b;
        b.engine.start(street());
        b.run(2);
        b.engine.setSurroundings(false);
        const int updates = fake::map_updates;
        b.run(1);
        CHECK(!b.s.around && fake::map_updates == updates && b.s.tracks.size() == 2);
        b.engine.setSurroundings(true);
        b.run(1);
        CHECK(b.s.around);
        b.pictures = false;                               // no camera: nothing old
        b.run(1.5);
        CHECK(!b.s.around);
    }
    for (const char* model : {"", "missing", "scene"}) {  // Without the network, or when it fails: the warnings go on.
        fake::clear();
        fake::gap = 25; fake::closing = 14;
        fake::scene_works = false;
        Bench b;
        EngineConfig c = street();
        c.scene_model = model;
        CHECK(b.engine.start(c));
        b.run(2);
        CHECK(b.s.alert.kind == AlertKind::CLOSING_IN && b.s.alert.level == AlertLevel::CRITICAL);
        CHECK(fake::map_looks == 0 && !(model[0] == 0 && b.s.around));
    }
}

/// A scene network that takes half a second: no picture, no state and no warning waits for it.
void warningsNeverWait() {
    fake::clear();
    fake::scene_ms = 500;
    fake::detector_ms = 5;
    fake::gap = 25; fake::closing = 14;
    fake::knows_lights = true;
    const Camera camera;
    auto engine = std::make_unique<Engine>();
    engine->start(street(false));
    CameraPose saved;
    saved.valid = true; saved.progress = 1;
    engine->restorePose(saved);
    engine->setTier(2);
    double longest = 0, first_warning = 0;
    LiveState s;
    const double begin = now();
    while (now() < begin + 2.5) {
        engine->imu(now(), {0, 0, -9.8f}, {});
        engine->gps(fix(now(), 20));
        const double a = now();
        engine->picture(camera.at(a));
        engine->stateAt(now(), s);
        longest = std::max(longest, now() - a);
        if (first_warning == 0 && s.alert.kind == AlertKind::CLOSING_IN) first_warning = now() - begin;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(fake::scene_looks >= 2 && fake::scene_looks <= 4);              // one at the street and one at the car, then it rests
    CHECK(longest < 0.25 && first_warning > 0 && first_warning < 0.8);
    CHECK(s.perf.vision_fps > 10 && fake::map_disorder == 0);
    CHECK(s.around);
    // A look that is under way when everything is forgotten does not come back.
    const int looks = fake::scene_looks;
    while (fake::scene_looks == looks && now() < begin + 8) { engine->gps(fix(now(), 20)); engine->picture(camera.at(now())); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    engine->setSurroundings(false);
    engine->setSurroundings(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    engine->stateAt(now(), s);
    CHECK(!s.around);
    engine.reset();                                       // ends in the middle of the work
}

/// A vehicle that begins to become dangerous is looked at again, and only a clear contradiction takes the warning back.
void looksAgain() {
    const int road = static_cast<int>(Surface::ROAD), moving = static_cast<int>(Surface::MOVING);
    const auto critical = [](const LiveState& s) { return s.alert.kind == AlertKind::CLOSING_IN && s.alert.level == AlertLevel::CRITICAL; };
    struct { const char* name; const char* model; int shows; bool works, warns; } cases[] = {
        {"only road", "scene", road, true, false}, {"a car", "scene", moving, true, true}, {"nothing to be told", "scene", -1, true, true},
        {"network fails", "scene", road, false, true}, {"no network", "", road, true, true}};
    for (const auto& c : cases) for (const int tier : {0, 1, 2}) for (const bool map : {true, false}) {
        fake::clear();
        fake::gap = 25; fake::closing = 14;
        fake::close_shows = c.shows;
        fake::scene_works = c.works;
        Bench b;
        EngineConfig k = street();
        k.scene_model = c.model;
        CHECK(b.engine.start(k));
        b.engine.setTier(tier);
        b.engine.setSurroundings(map);
        b.run(3, 0.05);
        if (critical(b.s) != c.warns) std::printf("    %s, tier %d\n", c.name, tier);
        CHECK(critical(b.s) == c.warns && b.s.lead() && b.s.lead()->refuted == !c.warns);
        CHECK((fake::closeups > 0) == (c.model[0] != 0 && c.works));
        if (fake::closeups > 0) CHECK(2 * fake::close_width >= fake::kSceneWidth);          // not enlarged more than twice
    }
    {   // Nobody is dangerous: not one look more.
        fake::clear();
        fake::closing = 1;
        Bench b;
        b.engine.start(street());
        b.run(3, 0.05);
        CHECK(fake::scene_looks > 0 && fake::closeups == 0 && !b.s.lead()->refuted);
    }
    {   // The picture shows a thing that does not grow, though the distance seems to shrink. No network needed.
        fake::clear();
        fake::gap = 25; fake::closing = 14;
        Bench b;
        for (int y = 0; y < b.camera.h; ++y) for (int x = 0; x < b.camera.w; ++x)
            b.camera.buffer[static_cast<size_t>(y * b.camera.w + x)] = static_cast<uint8_t>(60 + (x * 37 + y * 11) % 90 + (x / 9 % 2) * 60);
        b.engine.start(config());
        b.run(3);
        CHECK(b.s.lead() && b.s.lead()->refuted && b.s.alert.kind != AlertKind::CLOSING_IN);
    }
    {   // Before the position is known nobody is warned, and nobody looks again.
        fake::clear();
        fake::learning = true;
        fake::gap = 25; fake::closing = 14;
        fake::close_shows = road;
        Bench b;
        b.engine.start(street());
        b.run(3);
        CHECK(fake::closeups == 0 && b.s.alert.kind != AlertKind::CLOSING_IN);
    }
}

/// Whoever asks while the network is at work or at rest is told so before, and loses no turn.
void restsBetweenCloseups() {
    fake::clear();
    fake::scene_ms = 50;
    fake::picture_width = 1280;
    SceneWorker w;
    CHECK(w.width(1) == 0);                               // nothing was opened yet
    w.open("scene", 1);
    const auto wait = [](const std::function<bool()>& done) {
        for (int i = 0; i < 400 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return done();
    };
    const auto closeup = [](Time t) { Closeup c; c.track = 7; c.t = t; c.cut.cam.width = c.cut.cam.height = 64; c.cut.rgb.resize(64 * 64 * 3); return c; };
    std::vector<SceneWorker::Answer> heard;
    const auto answered = [&] { for (auto& a : w.answers()) heard.push_back(std::move(a)); return !heard.empty(); };
    CHECK(wait([&] { return w.width(1) == fake::kSceneWidth; }));
    CHECK(w.ask(closeup(1)));
    CHECK(w.width(1.01) == 0 && !w.ask(closeup(1.01)));   // still at work
    CHECK(wait(answered));
    CHECK(w.width(1.1) == 0 && !w.ask(closeup(1.1)));     // a look took 50 ms: at rest for 150 ms
    CHECK(w.width(10) == fake::kSceneWidth && w.ask(closeup(10)));
    heard.clear();
    CHECK(wait(answered));
    w.open("missing", 1);
    CHECK(w.width(20) == 0 && !w.ask(closeup(20)));       // another network is loading
}

/// The engine tells the second look that the network rests. Otherwise a vehicle would lose its turn: it counts as looked at, but nobody looked.
void noTurnIsLost() {
    fake::clear();
    fake::gap = 25; fake::closing = 14;
    fake::scene_ms = 57;                                  // so it rests for 170 ms: every third picture finds it free
    Camera camera;
    Engine e;
    CHECK(e.start(street(false)));
    e.setSurroundings(false);
    const double begin = now(), step = 0.08;
    int before = 0;
    for (int i = 0; i < 75; ++i) {
        const double t = begin + step * i;
        while (now() < t) std::this_thread::sleep_for(std::chrono::microseconds(200));
        e.imu(t, {0, 0, -9.8f}, {});
        if (i % 10 == 0) e.gps(fix(t, 20));
        e.picture(camera.at(t));
        if (i == 14) before = fake::closeups;
    }
    const int looks = fake::closeups - before;            // of 60 pictures: 20. If it asked in vain every fourth one: 15
    if (looks < 18) std::printf("    %d closeups\n", looks);
    CHECK(looks >= 18);
}

void worksWithMissingParts() {
    LiveState s;
    {   // No detector: speed, lanes and signs go on, and the driver is told that nobody watches the traffic.
        fake::clear();
        fake::limit = 50;
        Bench b;
        CHECK(!b.engine.start(config("missing", "signs")));
        b.speed = 13;
        b.run(8);
        CHECK(b.engine.stateAt(b.t, s));
        CHECK(fake::looks == 0 && s.tracks.empty() && s.lead_id == 0 && std::isinf(s.headway));
        CHECK(s.view.sight == Sight::BLIND && s.alert.kind == AlertKind::LIMITED_VIEW);
        CHECK(s.lanes.valid && s.limit.kmh == 50);
        NEAR(s.ego.speed, 13, 1e-3);
    }
    {   // The network gives no answer any more: the road is not empty, nobody looks at it.
        fake::clear();
        Bench b;
        b.engine.start(config());
        b.run(2);
        CHECK(b.s.view.sight == Sight::GOOD && b.s.tracks.size() == 2);
        fake::sees = false;
        b.run(8);
        CHECK(b.s.view.sight == Sight::BLIND && b.s.alert.kind == AlertKind::LIMITED_VIEW);
        fake::sees = true;
        b.run(2);
        CHECK(b.s.view.sight == Sight::GOOD && b.s.tracks.size() == 2);
    }
    {   // No signs.
        Bench b;
        CHECK(!b.engine.start(config("good", "missing")));
        b.run(2);
        CHECK(b.s.limit.kmh == 0 && b.s.tracks.size() == 2 && b.s.view.sight == Sight::GOOD);
    }
    {   // No GPS and no inertial sensors: distances still work, speed and headway stay unknown.
        fake::clear();
        fake::gap = 20; fake::closing = 10;
        Bench b;
        CHECK(b.engine.start(config()));
        b.sensors = false;
        b.run(3);
        CHECK(b.s.tracks.size() == 2 && std::isinf(b.s.ego.speed_sigma) && std::isinf(b.s.headway) && !b.s.ego.gps_ok);
        CHECK(b.s.alert.kind == AlertKind::CLOSING_IN && b.s.alert.level == AlertLevel::CRITICAL);
    }
    {   // No camera at all, or it stops: nothing old is shown.
        fake::clear();
        fake::limit = 80;
        Bench b;
        b.engine.start(config("good", "signs"));
        b.pictures = false;
        b.run(1);
        CHECK(b.s.view.sight == Sight::BLIND && b.s.tracks.empty() && b.s.perf.vision_fps == 0);
        b.pictures = true;
        b.run(2);
        CHECK(b.s.view.sight == Sight::GOOD && b.s.tracks.size() == 2 && b.s.limit.kmh == 80);
        b.pictures = false;
        b.run(1.5);
        CHECK(b.s.view.sight == Sight::BLIND && b.s.tracks.empty() && !b.s.lanes.valid && b.s.lead_id == 0 && b.s.perf.vision_fps == 0);
        CHECK(b.s.limit.kmh == 80);
        b.run(5);
        CHECK(b.s.limit.kmh == 0);                        // a sign may have been missed
        CHECK(b.s.pose.valid);
    }
    for (const double before : {2.0, 2.1}) {              // The limit does not return with the first picture, whether signs are read in it or not.
        fake::clear();
        fake::limit = 80;
        Bench b;
        b.engine.start(config("good", "signs"));
        b.run(before);
        CHECK(b.s.limit.kmh == 80);
        fake::limit = 0;
        b.pictures = false;
        b.run(6);
        b.pictures = true;
        bool back = false;
        for (int i = 0; i < 10; ++i) { b.run(0.1); back = back || b.s.limit.kmh != 0; }
        CHECK(!back);
    }
    {   // All sensors stop: the last speed is not shown for ever.
        fake::clear();
        Bench b;
        b.engine.start(config());
        b.run(2);
        b.sensors = false;
        b.run(2);
        CHECK(b.s.ego.speed_sigma < 1 && b.s.ego.gps_ok);
        b.run(2);
        CHECK(std::isinf(b.s.ego.speed_sigma) && !b.s.ego.gps_ok);
    }
    {   // Pictures that make no sense.
        fake::clear();
        Bench b;
        b.engine.start(config());
        b.run(1);
        const int looks = fake::looks;
        Picture p = b.camera.at(b.t + 1);
        p.y = nullptr;
        b.engine.picture(p);
        p = b.camera.at(b.t + 1); p.cam.fx = 0;
        b.engine.picture(p);
        p = b.camera.at(std::nan(""));
        b.engine.picture(p);
        p = b.camera.at(b.t - 0.5);                       // older than the last one
        b.engine.picture(p);
        p = b.camera.at(b.t + 1); p.cam.width = 10;
        b.engine.picture(p);
        CHECK(fake::looks == looks);
        b.engine.setTier(2);
        b.t += 0.1;
        b.engine.picture(b.camera.at(b.t));
        b.engine.picture(b.camera.at(b.t));               // the same one again
        CHECK(fake::looks == looks + 1);
        b.engine.setTier(1);
        b.engine.picture(b.camera.at(b.t + 1000));        // one wrong time must not end the analysis
        b.run(1);
        CHECK(fake::looks == looks + 12);
        b.engine.imu(std::nan(""), {}, {});
        b.engine.gps(fix(std::nan(""), 99));
        b.run(1);
        NEAR(b.s.ego.speed, 20, 1e-3);
    }
}

void calibrationIsKept() {
    fake::clear();
    Bench b;
    CameraPose saved;
    saved.pitch = 0.07f; saved.progress = 1; saved.valid = true;
    b.engine.restorePose(saved);                          // before start, as the app may do it
    NEAR(b.engine.pose().pitch, 0.07, 1e-6);              // not lost if the camera never starts
    b.engine.start(config());
    b.run(0.3);
    CHECK(fake::restored == 1);
    NEAR(b.s.pose.pitch, 0.07, 1e-6);
    b.engine.recalibrate();
    CHECK(b.engine.pose().progress == 0);
    b.run(0.1);
    CHECK(b.s.pose.pitch == 0 && b.s.pose.progress < 0.5f);
    b.run(1);
    CHECK(b.engine.pose().valid);
    // Turned phone: other picture size, everything about the scene starts again.
    const int resets = fake::resets;
    b.camera = Camera(480, 640);
    b.run(0.1);
    CHECK(fake::resets == resets + 1 && b.s.pose.progress < 0.5f);
    // Second drive with the same engine: pose stays, the rest is forgotten.
    b.run(1);
    const uint32_t serial = b.s.alert.serial;
    CHECK(b.engine.start(config()));
    LiveState s;
    CHECK(!b.engine.stateAt(b.t, s));
    b.t = 10;                                             // even with another clock
    b.run(0.2);
    CHECK(b.s.t < 11 && b.s.pose.valid && b.s.alert.serial >= serial);
    // Settings made before start() are not replaced by its defaults.
    fake::gap = 25; fake::closing = 14;
    for (const bool wanted : {true, false}) {
        Bench c;
        VehicleShape car;
        WarningSettings w;
        car.width = 2.05f;
        w.closing_in = wanted;
        c.engine.configure(car, w);
        c.engine.start(config());
        c.run(1);
        NEAR(fake::own_width, 2.05, 1e-6);
        CHECK((c.s.alert.kind == AlertKind::CLOSING_IN) == wanted);
    }
}

/// Two displays and the recorder ask; the warning still counts once.
void warnsOnce() {
    fake::clear();
    fake::gap = 25; fake::closing = 14;
    Bench b;
    b.engine.start(config());
    LiveState other;
    uint32_t serial = 0;
    int alerts = 0;
    for (int i = 0; i < 200; ++i) {
        b.run(0.01);
        b.engine.stateAt(b.t - 0.004, other);
        b.engine.stateAt(b.t + 0.003, other);
        if (other.alert.serial != serial) ++alerts;
        serial = other.alert.serial;
    }
    CHECK(other.alert.kind == AlertKind::CLOSING_IN && other.alert.level == AlertLevel::CRITICAL);
    CHECK(alerts == 1 && serial == 1);
    fake::reliable = false;
    b.run(2);
    CHECK(b.s.alert.kind == AlertKind::NONE);
}

void recordsTheTrip() {
    const std::string path = (std::filesystem::temp_directory_path() / ("miles_engine_" + std::to_string(::getpid()))).string();
    fake::clear();
    for (const bool display : {true, false}) {            // also when no screen is on
        Bench b;
        b.display = display;
        b.engine.start(street());
        b.run(1);
        CHECK(!b.engine.stopTrip());                      // none is running
        CHECK(b.engine.startTrip(path, "{\"car\":1}"));
        CHECK(!b.engine.startTrip(path + "2", "{}"));     // one at a time
        fake::gap = 40; fake::closing = 0;
        b.run(4);
        fake::gap = 25; fake::closing = 14;
        b.run(2);
        CHECK(b.engine.stopTrip());
        CHECK(!b.engine.startTrip(path, "{}"));           // exists
        TripReader r;
        LiveState s;
        CHECK(r.open(path) && r.info() == "{\"car\":1}");
        NEAR(r.duration(), 6, 0.35);
        CHECK(r.stateAt(2, s) && s.tracks.size() == 2);
        NEAR(s.ego.speed, 20, 0.02);
        NEAR(s.tracks[0].x, 40, 0.2);
        CHECK(s.around && s.around->things.size() == 1 && s.around->ground);
        const float lamp = s.around ? s.around->things[0].x : 0;
        CHECK(r.stateAt(3, s) && s.around);
        NEAR(lamp - (s.around ? s.around->things[0].x : 0), 20, 0.4);      // a second further on
        CHECK(r.moments().size() == 1 && r.moments()[0].kind == AlertKind::CLOSING_IN);
        CHECK(r.moments().size() == 1 && r.moments()[0].t > 4 && r.moments()[0].t < 5.5f);
        std::filesystem::remove(path);
    }
    {   // Behind another app there may be neither camera nor screen; the way still belongs to the trip.
        fake::clear();
        Bench b;
        b.engine.start(config());
        b.run(1);
        CHECK(b.engine.startTrip(path, "{}"));
        b.display = b.pictures = false;
        b.run(5);
        CHECK(b.engine.stopTrip());
        TripReader r;
        LiveState s;
        CHECK(r.open(path));
        NEAR(r.duration(), 4.7, 0.2);                     // begins when the screen has been silent for a moment
        CHECK(r.stateAt(4, s) && s.view.sight == Sight::BLIND && s.tracks.empty());
        NEAR(s.ego.speed, 20, 0.02);
        std::filesystem::remove(path);
    }
    Engine e;
    CHECK(!e.startTrip("/no/such/folder/trip", "{}"));
}

/// Sensors, vision, two displays and the user at the same time. Meant to be run with the thread sanitizer.
void manyThreads() {
    fake::clear();
    fake::detector_ms = 25;
    fake::gap = 60;
    const std::string path = (std::filesystem::temp_directory_path() / ("miles_threads_" + std::to_string(::getpid()))).string();
    Engine engine;
    EngineConfig c = config("good", "signs");
    c.scene_model = "scene";
    fake::scene_ms = 15;
    fake::knows_lights = true;
    CHECK(engine.start(c));
    CHECK(engine.startTrip(path, "{}"));
    std::atomic<bool> stop{false};
    std::atomic<int>  backwards{0}, torn{0}, states[2] = {};
    std::vector<double> waits[2];
    std::vector<std::thread> threads;
    threads.emplace_back([&] {                            // inertial sensors, 200 per second
        while (!stop) { engine.imu(now(), {0, 0, -9.8f}, {}); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    });
    threads.emplace_back([&] {                            // GPS and barometer
        while (!stop) { engine.gps(fix(now(), 25)); engine.pressure(now(), 950); std::this_thread::sleep_for(std::chrono::milliseconds(40)); }
    });
    threads.emplace_back([&] {                            // camera
        const Camera camera;
        while (!stop) engine.picture(camera.at(now()));
    });
    for (int k = 0; k < 2; ++k)
        threads.emplace_back([&, k] {                     // displays
            LiveState s;
            Time last = 0;
            uint32_t serial = 0;
            while (!stop) {
                const auto a = std::chrono::steady_clock::now();
                const bool known = engine.stateAt(now(), s);
                waits[k].push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count());
                if (known) {
                    if (s.t < last || s.alert.serial < serial) ++backwards;
                    if (s.lead_id && (!s.lead() || s.lead()->box.x0 != 100)) ++torn;
                    last = s.t;
                    serial = s.alert.serial;
                    ++states[k];
                }
                std::this_thread::sleep_for(std::chrono::microseconds(k ? 3000 : 700));
            }
        });
    threads.emplace_back([&] {                            // somebody plays with the settings
        CameraPose p;
        for (int i = 0; !stop; ++i) {
            engine.setTier(i % 3);
            WarningSettings w;
            w.closing_sensitivity = 0.7f + 0.1f * static_cast<float>(i % 6);
            engine.configure(VehicleShape(), w);
            p = engine.pose();
            if (i % 7 == 3) engine.restorePose(p);
            if (i % 11 == 5) engine.recalibrate();
            if (i % 5 == 2) engine.setSurroundings(i % 2 == 0);
            if (i % 13 == 6) { engine.stopTrip(); std::filesystem::remove(path); engine.startTrip(path, "{}"); }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });
    std::this_thread::sleep_for(std::chrono::seconds(3));
    LiveState s;
    engine.stateAt(now(), s);
    CHECK(s.perf.vision_fps > 1);
    CHECK(s.perf.latency_ms >= 25);                       // exposure to result, on the real clock
    stop = true;
    for (std::thread& t : threads) t.join();
    engine.stopTrip();
    std::filesystem::remove(path);
    CHECK(backwards == 0 && torn == 0 && states[0] > 100 && states[1] > 50);
    std::vector<double> all = waits[0];
    all.insert(all.end(), waits[1].begin(), waits[1].end());
    std::sort(all.begin(), all.end());
    const double median = all[all.size() / 2];
    std::printf("stateAt() while a picture takes 25 ms: median %.0f us, 99 %% %.0f us, slowest %.0f us (%zu calls)\n", median,
                all[all.size() * 99 / 100], all.back(), all.size());
    CHECK(median < 2000);                                 // far below one picture, also with a sanitizer
}

} // namespace

int main() {
    joinsEverything();
    movesOnBetweenPictures();
    linesBelongToTheCar();
    widthCountsInTheLane();
    effortFollowsTier();
    learnsQuicklyOnSlowPhones();
    slowPhones();
    looksAround();
    warningsNeverWait();
    looksAgain();
    restsBetweenCloseups();
    noTurnIsLost();
    worksWithMissingParts();
    calibrationIsKept();
    warnsOnce();
    recordsTheTrip();
    manyThreads();
    return REPORT();
}
