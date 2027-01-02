/// The engine and its off-road mode, with stand-ins for both and everything else: who gets what and when, switching, threads;
/// and the lists that go to Kotlin.

#include "check.hpp"
#include "fakes.hpp"
#include "fake_offroad.hpp"
#include "jni/offroad_arrays.hpp"
#include "miles/engine.hpp"
#include <cmath>
#include <ctime>

using namespace miles;

namespace {

constexpr int kWide = 640, kHigh = 480;
const std::vector<uint8_t> kGray(static_cast<size_t>(kWide * kHigh * 3 / 2), 128);

Picture picture(Time t) {
    Picture p;
    p.t = t;
    p.cam = {kWide, kHigh, 512, 512, 319.5f, 239.5f};
    p.width = kWide; p.height = kHigh;
    p.y = kGray.data(); p.u = p.y + kWide * kHigh; p.v = p.u + kWide * kHigh / 4;
    p.y_stride = kWide; p.uv_stride = kWide / 2;
    p.exposure = 0.008f; p.readout = 0.021f;
    return p;
}
GpsFix fix(Time t, float speed) { GpsFix g; g.t = t; g.lat = 48; g.lon = 11; g.speed = speed; g.has_speed = true; g.accuracy = 4; return g; }

EngineConfig config() {
    EngineConfig c;
    c.detector_model = "good";
    c.step_by_step = true;
    return c;
}

/// Everything the phone delivers, in the right order on one thread: 20 pictures per second.
struct Bench {
    Engine engine;
    Time   t = 1000;
    LiveState s;
    Vec3   force{0, 0, -9.8f};
    Bench() { fake::clear(); fake::clearOffRoad(); engine.start(config()); }
    void run(double seconds) {
        const int n = static_cast<int>(seconds * 200 + 0.5);
        for (int i = 0; i < n; ++i) {
            t += 0.005;
            engine.accel(t, force);
            engine.gyro(t + 0.001, {});
            if (i % 2 == 0) engine.imu(t, force, {});
            if (i % 200 == 0) { engine.gps(fix(t, 5)); engine.pressure(t, 900); }
            if (i % 10 == 0) engine.picture(picture(t));
            if (i % 10 == 5) engine.stateAt(t, s);
        }
    }
    bool rough(const OffRoadConfig& c = {}) { return engine.setOffRoad(&c); }
};

void offMeansNothing() {
    Bench b;
    CHECK(!b.engine.offRoad());
    b.run(2);
    CHECK(b.engine.setOffRoad(nullptr));
    b.engine.recalibrate();
    b.run(1);
    CHECK(fake::offers == 0 && fake::accels == 0 && fake::gyros == 0 && fake::fixes == 0 && fake::pressures == 0 && fake::open == 0 && fake::steep == 0);
}

/// Pictures go to SLAM before anybody skips them; the ground network gets the finished one.
void passesEverythingOn() {
    for (const int tier : {0, 1}) {
        Bench b;
        b.engine.setTier(tier);
        CHECK(b.rough());
        CHECK(b.engine.offRoad() && fake::open == 1);
        CHECK(fake::rough_tier == tier);
        b.run(2);
        CHECK(fake::offers == 40);
        CHECK(tier == 0 ? fake::looks <= 11 : fake::looks == 40);
        CHECK(fake::accels == 400 && fake::gyros == 400 && fake::fixes == 2 && fake::pressures == 2);
        NEAR(fake::exposure, 0.008, 1e-6); NEAR(fake::readout, 0.021, 1e-6);
        CHECK(fake::ground_looks == 0);                   // it did not want any
        CHECK(fake::steep == 2);                          // both filters
        b.engine.setTier(2);
        CHECK(fake::rough_tier == 2);
    }
    Bench b;
    fake::wants = true;
    fake::learning = true;
    b.rough();
    b.run(0.2);
    CHECK(fake::ground_looks == 4 && fake::picture_rgb == kWide * kHigh * 3);
    NEAR(fake::horizon, 240, 1e-3);                       // nobody knows better yet
    CHECK(fake::yaw == 0);
    fake::learning = false;
    b.run(1);
    CHECK(b.s.pose.valid);
    CameraPose p = b.engine.pose();
    p.pitch = 0.1f;                                       // looks down: the horizon is higher in the picture
    p.yaw = 0.2f;
    b.engine.restorePose(p);
    b.run(0.2);
    NEAR(fake::horizon, 239.5 - 512 * std::tan(0.1), 1.5);
    NEAR(fake::yaw, 0.2, 1e-6);                           // the tilt meter learns how the phone sits
    CHECK(b.s.tracks.size() == 2 && b.s.view.sight == Sight::GOOD);        // and the analysis goes on as before
    Picture broken = picture(b.t + 1);
    broken.y = nullptr;
    b.engine.picture(broken);
    CHECK(fake::ground_looks > 0);
}

void endsAndChanges() {
    {   // A new trip ends it, and the way stays; the filters know flat roads again.
        Bench b;
        b.rough();
        b.run(0.5);
        b.engine.start(config());
        b.run(0.1);
        CHECK(!b.engine.offRoad() && fake::open == 0 && fake::kept == 1 && fake::thrown == 0 && fake::steep == 0);
    }
    {   // The driver decides about the way.
        Bench b;
        b.rough();
        CHECK(b.engine.setOffRoad(nullptr, false));
        CHECK(fake::thrown == 1 && fake::open == 0);
        CHECK(b.engine.setOffRoad(nullptr, false));       // twice does no harm
        CHECK(fake::thrown == 1 && fake::kept == 0);
        b.rough();
        b.rough();                                        // anew
        CHECK(fake::open == 1 && fake::kept == 1);
    }
    CHECK(fake::open == 0);                               // the engine is gone
    {   // Never together with the camera alone; the later wish counts.
        Bench b;
        b.rough();
        b.run(0.5);
        CHECK(b.engine.setCameraOnly("road"));
        b.run(0.5);
        CHECK(!b.engine.offRoad() && fake::kept == 1 && fake::steep == 0);
        NEAR(b.s.ego.speed, 15, 0.1);                     // what the camera sees
        b.rough();
        b.run(1.5);
        CHECK(b.engine.offRoad());
        NEAR(b.s.ego.speed, 5, 0.1);                      // what the sensors say
        CHECK(!b.engine.setCameraOnly("missing"));
        CHECK(b.engine.offRoad());                        // that wish could not be fulfilled
        CHECK(b.engine.setCameraOnly("") && b.engine.offRoad());
    }
    {   // It cannot begin: everything else goes on.
        Bench b;
        b.engine.setCameraOnly("road");
        fake::opens = false;
        CHECK(!b.rough());
        b.run(1);
        CHECK(!b.engine.offRoad() && fake::steep == 0);
        NEAR(b.s.ego.speed, 15, 0.1);
    }
}

/// Only a certain turn counts. Bad ground alone must not take the zero of the tilt meter away.
void phoneTurned() {
    const auto turn = [](Bench& b, MountTurn::Kind k) { fake::mount_kind = static_cast<int>(k); ++fake::mount_turns; b.run(0.1); };
    Bench b;
    fake::mount_turns = 3;                                // from before the mode
    OffRoadConfig c;
    c.slam.lens_height = 1.4f;
    b.rough(c);
    b.run(0.5);
    CHECK(fake::forgotten == 0);
    turn(b, MountTurn::Kind::MAYBE);
    turn(b, MountTurn::Kind::LOST);
    CHECK(fake::forgotten == 0);
    turn(b, MountTurn::Kind::TURNED);
    CHECK(fake::forgotten == 1 && fake::lens_height == 0);
    turn(b, MountTurn::Kind::HELD);
    CHECK(fake::forgotten == 1);
    turn(b, MountTurn::Kind::LOST);                       // put back somehow
    CHECK(fake::forgotten == 2);
    b.engine.recalibrate();
    CHECK(fake::forgotten == 3);
    b.run(0.2);
    CHECK(fake::forgotten == 3);
}

/// Creeping over a ledge feels like a phone that is tipped. Gravity knows better, some seconds later.
void tippedOrLedge() {
    Bench b;
    b.rough();
    b.run(20);
    fake::mount_kind = static_cast<int>(MountTurn::Kind::TURNED);
    fake::mount_pitch = -0.33f;
    ++fake::mount_turns;
    b.run(30);
    CHECK(fake::forgotten == 0);                          // as level as before
    ++fake::mount_turns;
    b.force = {9.8f * std::sin(0.3f), 0, -9.8f * std::cos(0.3f)};
    b.run(15);
    CHECK(fake::forgotten == 0);
    b.run(4);
    CHECK(fake::forgotten == 1);
    b.run(20);
    CHECK(fake::forgotten == 1);
    fake::mount_kind = static_cast<int>(MountTurn::Kind::HELD);
    ++fake::mount_turns;
    b.run(0.1);
    fake::mount_kind = static_cast<int>(MountTurn::Kind::TURNED);
    ++fake::mount_turns;
    b.run(0.1);
    CHECK(fake::forgotten == 2);                          // a hand was there: no doubt
}

/// Somebody plays with the switches while everything runs. Meant to be run with the thread sanitizer.
void fiftySwitches() {
    fake::clear();
    fake::clearOffRoad();
    fake::detector_ms = 5;
    fake::wants = true;
    fake::opening_ms = 3;
    const auto now = [] { timespec t{}; clock_gettime(CLOCK_BOOTTIME, &t); return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec); };
    const auto rest = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    auto engine = std::make_unique<Engine>();
    EngineConfig config_ = config();
    config_.step_by_step = false;
    CHECK(engine->start(config_));
    std::atomic<bool> stop{false};
    std::atomic<int>  pictures{0};
    std::vector<std::thread> threads;
    threads.emplace_back([&] { while (!stop) { engine->accel(now(), {0, 0, -9.8f}); engine->gyro(now(), {}); engine->imu(now(), {0, 0, -9.8f}, {}); rest(1); } });
    threads.emplace_back([&] { while (!stop) { engine->gps(fix(now(), 5)); engine->pressure(now(), 950); rest(4); } });
    threads.emplace_back([&] { while (!stop) { engine->picture(picture(now())); ++pictures; rest(1); } });
    threads.emplace_back([&] {
        LiveState s;
        OffRoadState r;
        while (!stop) { engine->stateAt(now(), s); if (const auto o = engine->offRoad()) { o->at(now(), r); o->line(); o->terrain(); } rest(2); }
    });
    threads.emplace_back([&] { for (int i = 0; !stop; ++i) { if (i % 3 == 0) engine->recalibrate(); ++fake::mount_turns; fake::mount_kind = 1; engine->setTier(i % 3); rest(7); } });
    for (int i = 0; i < 50; ++i) {
        const OffRoadConfig c;
        CHECK(engine->setOffRoad(&c));
        rest(40);
        if (i % 2) CHECK(engine->setCameraOnly("road")); else CHECK(engine->setOffRoad(nullptr, i % 4 == 0));
        CHECK(!engine->offRoad());
        rest(4);
        if (i % 2) CHECK(engine->setCameraOnly(""));
        if (i == 25) CHECK(engine->start(config_));
    }
    const OffRoadConfig c;
    engine->setOffRoad(&c);
    stop = true;
    for (std::thread& t : threads) t.join();
    engine.reset();                                       // the drive ends while the mode is on
    std::printf("50 switches: %d pictures, %d offered, %d ground looks, %d turns of the phone\n", pictures.load(), fake::offers.load(), fake::ground_looks.load(), fake::forgotten.load());
    CHECK(fake::open == 0);
    CHECK(fake::kept + fake::thrown == 51 && fake::thrown == 12);
    CHECK(pictures > 100 && fake::offers > 50 && fake::forgotten > 10 && fake::ground_looks > 0);
}

// ---- lists for Kotlin

void wayAsNumbers() {
    WayLine l;
    CHECK(jni::wayNumbers(l, -1).size() == jni::kLineHead);
    l.version = 7; l.north_known = true; l.north = 0.5f; l.car_x = 3; l.car_y = -4; l.car_heading = 1;
    for (int i = 0; i < 3; ++i) { WayPoint p; p.x = static_cast<float>(i); p.y = 10; p.sigma = 0.5f; p.estimated = i == 1; p.gap = i == 2; l.points.push_back(p); }
    std::vector<float> v = jni::wayNumbers(l, 6);
    CHECK(v == (std::vector<float>{7, 1, 0.5f, 3, -4, 1, 3, 0, 10, 0.5f, 0, 1, 10, 0.5f, 1, 2, 10, 0.5f, 2}));
    v = jni::wayNumbers(l, 7);
    CHECK(v.size() == jni::kLineHead && v[6] == -1 && v[3] == 3);
    l.car_heading = NAN;                                  // nobody knows where the nose points, and nobody says north
    CHECK(std::isnan(jni::wayNumbers(l, 7)[5]) && jni::wayNumbers(l, 7)[4] == -4);
    l.home = {0, 2, 9};                                   // the way back leaves the middle out; a number beyond the end does no harm
    v = jni::wayNumbers(l, -1);
    CHECK(v[10] == jni::LINE_HOME && v[14] == jni::LINE_ESTIMATED && v[18] == (jni::LINE_GAP | jni::LINE_HOME));
    l.home.clear();
    l.version = jni::kLineVersions + 7;
    CHECK(jni::wayNumbers(l, 7).size() == jni::kLineHead);        // counted beyond what a float can tell
    for (const size_t n : {1999u, 2000u, 2001u, 2002u, 3999u, 4000u, 4001u, 25000u}) {
        l.points.assign(n, WayPoint());
        for (size_t i = 0; i < n; ++i) l.points[i].x = static_cast<float>(i);
        l.points[n / 2 + 1].gap = true;
        v = jni::wayNumbers(l, -1);
        const size_t count = static_cast<size_t>(v[6]);
        CHECK(v.size() == jni::kLineHead + count * jni::kLinePoint);
        CHECK(count <= jni::kLineMost && (n > jni::kLineMost || count == n) && count >= std::min<size_t>(n, 999));
        CHECK(v[jni::kLineHead] == 0 && v[v.size() - jni::kLinePoint] == static_cast<float>(n - 1));
        int gaps = 0;
        bool order = true;
        for (size_t k = 0; k < count; ++k) {
            const float* p = &v[jni::kLineHead + k * jni::kLinePoint];
            gaps += p[3] > 0;
            order = order && (k == 0 || p[0] > p[-4]);
        }
        CHECK(gaps == 1 && order);                        // no gap is lost by leaving points out
    }
}

void groundAsBytes() {
    TerrainView v;
    CHECK(jni::groundBytes(v).empty());
    v.columns = 2; v.rows = 1; v.cell = 0.5f;
    v.kind = {0, 255}; v.steep = {12, 255}; v.hidden = {0, 1};
    CHECK(jni::groundBytes(v) == (std::vector<uint8_t>{2, 1, 50, 0, 0, 255, 12, 255, 0, 1}));
    v.steep.pop_back();
    CHECK(jni::groundBytes(v).empty());                   // never half a picture
}

void poseAsRow() {
    SlamPose p;
    p.t = 12.5; p.state = SlamState::TRACKING; p.piece = 3; p.place = {1, 2, 3}; p.speed = {4, 5, 6};
    p.place_sigma = 7; p.heading_sigma = 8; p.size_sigma = 9;
    CHECK(jni::slamRow(p) == (std::array<double, 16>{12.5, 2, 3, 1, 2, 3, 1, 0, 0, 0, 4, 5, 6, 7, 8, 9}));
}

} // namespace

int main() {
    offMeansNothing();
    passesEverythingOn();
    endsAndChanges();
    phoneTurned();
    tippedOrLedge();
    fiftySwitches();
    wayAsNumbers();
    groundAsBytes();
    poseAsRow();
    return REPORT();
}
