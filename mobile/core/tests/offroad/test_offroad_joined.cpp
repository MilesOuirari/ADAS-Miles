/**
 * What OffRoad makes of a SLAM that tracks and of a ground network that sees: with stand-ins for Slam, GroundReader and TerrainMap, so
 * that it tests the joining alone. They are defined here and so take the place of the real ones of the library.
 */
#include "check.hpp"
#include "miles/offroad.hpp"
#include "offroad/ways.hpp"
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

// ---- stand-ins

namespace fake {
std::mutex mutex;
std::function<miles::SlamPose(miles::Time)> pose;   ///< What SLAM says for a time
std::deque<std::shared_ptr<miles::SlamView>> views; ///< Of the last 2 s, as slam.hpp promises
std::atomic<int> network_ms{0}, runs{0}, looks_entered{0}, points_entered{0}, drives{0}, wrong_view{0}, clears{0};
std::atomic<int> tier{-1};
std::atomic<bool> has_network{true};
}

namespace miles {
struct Slam::Impl { SlamSetup setup; };
Slam::Slam() : impl_(new Impl) {}
Slam::~Slam() = default;
void Slam::start(const SlamSetup& s) { impl_->setup = s; }
void Slam::stop() {}
void Slam::reset(const SlamSetup& s) { impl_->setup = s; }
void Slam::accel(Time, const Vec3&) {}
void Slam::gyro(Time, const Vec3&) {}
void Slam::gps(const GpsFix&) {}
void Slam::speedHint(Time, float, float) {}
bool Slam::offer(const Picture& p, float, float) {
    const std::lock_guard<std::mutex> lock(fake::mutex);
    auto v = std::make_shared<SlamView>();
    v->pose = fake::pose(p.t);
    v->lens_height = 1.5f;
    fake::views.push_back(v);
    if (fake::views.size() > 40) fake::views.pop_front();
    return true;
}
void Slam::setTier(int t) { fake::tier = t; }
SlamPose Slam::at(Time t) const { const std::lock_guard<std::mutex> lock(fake::mutex); if (fake::pose) return fake::pose(t); SlamPose p; p.t = t; return p; }
std::shared_ptr<const SlamView> Slam::view(Time t) const {
    const std::lock_guard<std::mutex> lock(fake::mutex);
    for (const auto& v : fake::views) if (std::fabs(v->pose.t - t) < 0.02) return v;
    return nullptr;
}
std::shared_ptr<const SlamView> Slam::view() const { const std::lock_guard<std::mutex> lock(fake::mutex); return fake::views.empty() ? nullptr : fake::views.back(); }
SlamSetup Slam::learned() const { SlamSetup s = impl_->setup; s.gyro_offset = {0.01f, 0, 0}; return s; }
SlamTimes Slam::times() const { SlamTimes t; t.pictures_per_second = 20; return t; }

struct GroundReader::Impl { bool loaded = false; };
GroundReader::GroundReader() : impl_(new Impl) {}
GroundReader::~GroundReader() = default;
bool GroundReader::load(const std::string&, int) { return impl_->loaded = fake::has_network; }
bool GroundReader::loaded() const { return impl_->loaded; }
float GroundReader::milliseconds() const { return static_cast<float>(fake::network_ms.load()); }
Box GroundReader::area(const Intrinsics&, float) const { return {0, 0, 4, 4}; }
bool GroundReader::run(const Image& i, const Box&, GroundLook& out) {
    std::this_thread::sleep_for(std::chrono::milliseconds(fake::network_ms));
    ++fake::runs;
    out.t = i.t;
    out.kind.assign(4, 0);
    return true;
}
struct TerrainMap::Impl { std::shared_ptr<const TerrainSheet> sheet = std::make_shared<TerrainSheet>(); };
TerrainMap::TerrainMap() : impl_(new Impl) {}
TerrainMap::~TerrainMap() = default;
bool TerrainMap::add(const GroundLook& l, const SlamView& v) { ++fake::looks_entered; if (std::fabs(l.t - v.pose.t) > 0.03) ++fake::wrong_view; return true; }
void TerrainMap::add(const SlamView&) { ++fake::points_entered; }
void TerrainMap::drove(const SlamPose& p, float height, float) { if (p.state == SlamState::TRACKING && height == 1.5f) ++fake::drives; }
void TerrainMap::clear() { ++fake::clears; }
std::shared_ptr<const TerrainSheet> TerrainMap::sheet() const { return impl_->sheet; }
} // namespace miles

// ---- the tests

using namespace ways;

namespace {

/// A car whose true poses SLAM tells, with pictures 20 times a second.
struct App {
    Car car{7};
    OffRoad road;
    Drifting slam;
    long n = 0;
    int pace = 300;                                 ///< 0.1 s of the drive takes at least so many microseconds
    bool images = true, lost = false, gps = false, blind = false;           ///< blind: STARTING and nothing else, as without a picture
    std::vector<uint8_t> bytes = std::vector<uint8_t>(64 * 64 * 2, 128);
    explicit App(bool step_by_step, bool trust = true) {
        fake::runs = fake::looks_entered = fake::points_entered = fake::drives = fake::wrong_view = fake::clears = 0;
        fake::views.clear();
        share();
        OffRoadConfig c;
        c.slam.step_by_step = step_by_step;
        c.ground_model = "stand-in";
        c.trust_slam = trust;
        CHECK(road.start(c));
        std::this_thread::sleep_for(std::chrono::milliseconds(30));         // the network is opened by a thread
    }
    ~App() { road.stop(false); fake::pose = nullptr; }
    void share() {
        SlamPose p = slam(car);
        if (lost) { p = SlamPose(); p.state = SlamState::LOST; }
        if (blind) { p = SlamPose(); p.state = SlamState::STARTING; }
        const std::lock_guard<std::mutex> lock(fake::mutex);
        fake::pose = [p](Time t) { SlamPose q = p; q.t = t; return q; };
    }
    void step(double v, double w) {
        car.step(v, w);
        if (n % 4 == 0) share();
        road.gyro(car.t, car.rate());
        road.accel(car.t, car.force());
        if (gps && n % 200 == 0) road.gps(car.fix());
        if (images && n % 10 == 0) {
            Picture p;
            p.t = car.t;
            road.offer(p, 0.01f, 0.01f);
            if (road.wantsImage(car.t)) { Image i; i.t = car.t; i.cam.width = i.cam.height = 4; i.rgb.assign(48, 0); road.look(i, 2); }
        }
        if (n % 20 == 0) std::this_thread::sleep_for(std::chrono::microseconds(pace));
        ++n;
    }
    void stand(double seconds) { for (int i = 0; i < seconds / Car::kStep; ++i) step(0, 0); }
    void follow(const Line& l, double v) {
        Follower f(l);
        double turn = 0;
        while (f.steer(car, std::max(4.0, v), turn)) step(v, turn);
    }
    OffRoadState now() const { OffRoadState s; CHECK(road.at(car.t, s)); return s; }
};

void withoutGps(bool step_by_step) {
    fake::network_ms = 0;
    fake::has_network = true;
    App a(step_by_step);
    a.road.setTier(2);
    CHECK(fake::tier == 2);
    a.stand(3);
    a.follow(corners({{0, 0}, {100, 0}, {150, 80}}), 4);
    OffRoadState s = a.now();
    CHECK(s.pose.state == SlamState::TRACKING && !s.place.known && s.way.state == WayState::FORWARD && s.ground_ready);
    NEAR(s.recorded, a.car.way, 0.06 * a.car.way);
    NEAR(static_cast<double>(s.speed), 4, 0.5);
    CHECK(s.speed_sigma < 1 && s.times.pictures_per_second == 20);
    const double seconds = a.car.t - 103;
    std::printf("%s: %d looks of the ground in %.0f s, %d entered, %d with the wrong view, wheels noted %d times\n", step_by_step ? "step by step" : "with threads", fake::runs.load(), seconds, fake::looks_entered.load(), fake::wrong_view.load(), fake::drives.load());
    CHECK(fake::runs > 2 * seconds && fake::runs < 3.6 * seconds && fake::looks_entered >= fake::runs - 2 && fake::wrong_view == 0 && fake::points_entered == 0);
    CHECK(fake::drives > 6 * seconds && s.ground_per_second > 2 && s.ground_per_second < 3.5f && a.road.terrain());
    CHECK(a.road.setup().gyro_offset.x == 0.01f);

    for (int i = 0; i < 3000 && std::fabs(wrap(a.car.heading + kPi - 1.01)) > 0.1; ++i) a.step(2, 0.6);
    a.road.goBack(true);
    s = a.now();
    CHECK(s.way.state == WayState::ON_WAY && s.way.estimated);
    NEAR(static_cast<double>(s.way.left), s.recorded, 25);
    a.road.setTier(0);                              // a hot phone looks rarely
    const int before = fake::runs;
    a.stand(20);
    CHECK(fake::runs - before >= 8 && fake::runs - before <= 12);
    a.road.reset({});
    CHECK(fake::clears == 1);
}

void lostAndFound() {
    fake::has_network = false;                      // and no network: only the points of SLAM
    App a(true);
    a.gps = true;
    a.stand(3);
    a.follow(corners({{0, 0}, {120, 0}}), 4);
    CHECK(fake::points_entered > 50 && fake::runs == 0 && !a.now().ground_ready && !a.road.wantsImage(a.car.t));
    a.lost = true;
    a.follow(corners({{120, 0}, {220, 40}}), 4);
    OffRoadState s = a.now();
    CHECK(s.pose.state == SlamState::LOST && s.place.known && !s.place.estimated);
    NEAR(s.recorded, a.car.way, 0.07 * a.car.way);  // GPS went on recording
    CHECK(std::isfinite(s.speed_sigma) && std::fabs(s.speed - 4) < 1);
    a.lost = false;
    a.follow(corners({{220, 40}, {320, 0}}), 4);
    s = a.now();
    NEAR(s.recorded, a.car.way, 0.07 * a.car.way);
}

/// SLAM runs, but there is no picture: it must be as if it did not run at all. Then pictures come, and for a while its metres are wrong.
void starting() {
    fake::has_network = false;
    App a(true);
    a.gps = a.blind = true;
    a.stand(3);
    a.follow(corners({{0, 0}, {120, 0}}), 4);
    OffRoadState s = a.now();
    CHECK(s.pose.state == SlamState::STARTING && s.place.known && !s.place.estimated);
    NEAR(s.recorded, a.car.way, 0.07 * a.car.way);
    NEAR(static_cast<double>(s.speed), 4, 1);
    a.blind = false;
    a.slam.size = 2.5;
    a.slam.state = SlamState::STARTING;
    a.follow(corners({{120, 0}, {220, 40}}), 4);
    s = a.now();
    NEAR(s.recorded, a.car.way, 0.07 * a.car.way);
    a.slam.size = 1.02;
    a.slam.state = SlamState::TRACKING;
    a.follow(corners({{220, 40}, {320, 0}, {420, 30}}), 4);
    s = a.now();
    NEAR(s.recorded, a.car.way, 0.07 * a.car.way);
    double n, e;
    a.car.map().to(s.place.lat, s.place.lon, n, e);
    CHECK(s.place.known && std::hypot(n - a.car.north, e - a.car.east) < 10);
    std::printf("STARTING: recorded %.0f of %.0f m, place off by %.1f m\n", s.recorded, a.car.way, std::hypot(n - a.car.north, e - a.car.east));
}

void notTrusted() {
    fake::has_network = true;
    App a(true, false);
    a.gps = true;
    a.slam.size = 3;                                // SLAM talks nonsense
    a.stand(3);
    a.follow(corners({{0, 0}, {150, 0}, {200, 80}}), 4);
    const OffRoadState s = a.now();
    CHECK(s.pose.state == SlamState::TRACKING);     // for the recorder
    double packet[OR_SIZE];
    packOffRoad(s, packet);
    CHECK(packet[OR_SLAM_STATE] == 0);              // or the screen would believe that the place comes from it
    NEAR(s.recorded, a.car.way, 0.07 * a.car.way);
    NEAR(static_cast<double>(s.speed), 4, 1);
}

void slowNetwork() {
    fake::network_ms = 400;
    App a(false);
    a.pace = 6000;
    a.stand(3);
    OffRoadState s;
    double longest = 0;
    Follower f(corners({{0, 0}, {60, 0}}));
    double turn = 0;
    while (f.steer(a.car, 4, turn)) {
        const auto from = std::chrono::steady_clock::now();
        a.step(4, turn);
        CHECK(a.road.at(a.car.t, s));
        longest = std::max(longest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    }
    std::printf("network of 400 ms: no call took longer than %.1f ms, %d looks\n", longest, fake::runs.load());
    CHECK(longest < 200 && fake::runs > 0);
    NEAR(s.recorded, a.car.way, 0.1 * a.car.way);
    const auto from = std::chrono::steady_clock::now();
    a.road.stop(false);
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count() < 1);
    fake::network_ms = 0;
}

} // namespace

int main() {
    withoutGps(true);
    withoutGps(false);
    lostAndFound();
    starting();
    notTrusted();
    slowNetwork();
    return REPORT();
}
