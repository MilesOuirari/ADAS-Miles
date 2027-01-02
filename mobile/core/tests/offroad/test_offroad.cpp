/// Everything joined, with SLAM saying nothing all the time: the first useful version of the app. And the packet, the kept list, the height.
#include "check.hpp"
#include "miles/offroad.hpp"
#include "offroad/climb.hpp"
#include "offroad/ways.hpp"
#include <cstring>
#include <filesystem>
#include <thread>

using namespace ways;

namespace {

const char* kFile = "test_offroad.way";

OffRoadConfig config(bool step_by_step) {
    OffRoadConfig c;
    c.way_file = kFile;
    c.slam.step_by_step = step_by_step;
    return c;
}

/// Feeds a made-up car into the whole thing, as the app does.
struct App {
    Car car;
    OffRoad road;
    long n = 0;
    bool paced = false;                             ///< With threads: 0.1 s of the drive takes at least half a millisecond, else the arrow is one of the past
    double ground = 0;                              ///< Height of the car [m]
    App(unsigned seed, const OffRoadConfig& c) : car(seed) { CHECK(road.start(c)); }
    void step(double v, double w) {
        car.step(v, w);
        road.gyro(car.t, car.rate());
        road.accel(car.t, car.force());
        if (n % 200 == 0 && car.gps_on) road.gps(car.fix());
        if (n % 20 == 0) road.pressure(car.t, static_cast<float>(1013.25 * std::pow(1 - (500 + ground) / 44330, 5.2553)));
        if (paced && n % 20 == 0) std::this_thread::sleep_for(std::chrono::microseconds(500));
        ++n;
    }
    void stand(double seconds) { for (int i = 0; i < seconds / Car::kStep; ++i) step(0, 0); }
    void follow(const Line& l, double v) {
        Follower f(l);
        double turn = 0;
        while (f.steer(car, std::max(4.0, v), turn)) step(v, turn);
    }
    OffRoadState now() const { OffRoadState s; CHECK(road.at(car.t, s)); return s; }
    /// Home by the arrow alone.
    bool home(double v, double most) {
        double want = 0;
        for (const double from = car.way; car.way - from < most;) {
            if (n % 20 == 0) {
                const OffRoadState s = now();
                if (s.way.state == WayState::ARRIVED) return true;
                if (s.way.state == WayState::ON_WAY || s.way.state == WayState::BESIDE) want = static_cast<double>(s.way.arrow) * 0.8;
            }
            step(v, std::clamp(want, -0.6, 0.6) * v / 4);
        }
        return false;
    }
};

std::vector<double> wholeDrive(bool step_by_step, bool talk) {
    std::filesystem::remove(kFile);
    App a(3, config(step_by_step));
    a.paced = !step_by_step;
    std::vector<double> bits;
    const auto keep = [&] { double p[OR_SIZE]; packOffRoad(a.now(), p); bits.insert(bits.end(), p, p + OR_SIZE); };
    const auto wait = [&] { if (!step_by_step) std::this_thread::sleep_for(std::chrono::milliseconds(60)); };
    OffRoadState s;
    CHECK(!a.road.at(a.car.t, s));
    a.car.hills = 8 * kDegree;
    a.stand(5);
    wait();
    s = a.now();
    CHECK(s.standing && (s.pose.state == SlamState::OFF || s.pose.state == SlamState::STARTING)   /* no picture: nothing known */ && s.way.state == WayState::EMPTY && s.place.known && !s.place.estimated);
    CHECK(s.climbed_known && std::fabs(s.climbed) < 1 && !s.ground_ready && !a.road.wantsImage(a.car.t) && !a.road.terrain());
    CHECK(a.road.zeroNow(a.car.t) && a.road.zero().set);
    keep();

    // Parked, and nobody can know where the nose points: no compass and no car in the picture of the way.
    double flat[OR_SIZE];
    packOffRoad(s, flat);
    CHECK(s.place.known && std::isnan(flat[OR_HEADING]) && !std::isnan(flat[OR_LAT]));

    const double lean0 = a.car.side, nose0 = a.car.nose;            // zero was set where the car stood
    Spread side, nose, speed;
    Follower f(corners({{0, 0}, {120, 0}, {170, 60}, {260, 60}, {330, 0}}));
    double turn = 0;
    while (f.steer(a.car, 5, turn)) {
        a.ground = 0.05 * a.car.way;
        a.step(5, turn);
        if (a.n % 20) continue;
        s = a.now();
        side.add((static_cast<double>(s.tilt.side) - (a.car.side - lean0)) / kDegree);
        nose.add((static_cast<double>(s.tilt.nose) - (a.car.nose - nose0)) / kDegree);
        speed.add(static_cast<double>(s.speed) - a.car.speed);
        if (a.n % 2000 == 0) keep();
    }
    wait();
    s = a.now();
    if (talk) std::printf("tilt off by %.1f / %.1f deg (90 %%), speed by %.2f m/s, recorded %.0f of %.0f m, climbed %.1f of %.1f m\n", side.at(.9), nose.at(.9), speed.at(.9), s.recorded, a.car.way, static_cast<double>(s.climbed), a.ground);
    CHECK(side.at(.9) < 3 && nose.at(.9) < 3 && speed.at(.9) < 1);
    CHECK(s.way.state == WayState::FORWARD);
    packOffRoad(s, flat);
    NEAR(wrap(flat[OR_HEADING] - a.car.heading), 0, 0.15);
    NEAR(wrap(static_cast<double>(a.road.line()->car_heading - a.road.line()->north) - a.car.heading), 0, 0.15);
    NEAR(s.recorded, a.car.way, 0.06 * a.car.way);
    NEAR(static_cast<double>(s.climbed), a.ground, 2);
    CHECK(!s.standing);

    const uint32_t version = a.road.line()->version;
    a.road.goBack(true);
    CHECK(!a.road.line()->home.empty() && a.road.line()->version != version);     // or the screen would never ask for them
    for (int i = 0; i < 4000; ++i) a.step(2.5, 0.6);                 // a turning circle
    CHECK(a.road.line()->home.size() > 100);
    CHECK(a.home(4, 700));
    wait();
    s = a.now();
    const double from = std::hypot(a.car.north, a.car.east);
    if (talk) std::printf("arrived %.0f m from the start, left %.0f m\n", from, static_cast<double>(s.way.left));
    CHECK(s.way.state == WayState::ARRIVED && from < 25);
    keep();

    a.road.goBack(false);
    a.road.newWay();
    wait();                                         // for the file only
    s = a.now();
    CHECK(s.recorded == 0 && s.way.state == WayState::EMPTY && !s.climbed_known && std::filesystem::file_size(kFile) == 40);
    const double way0 = a.car.way;
    a.follow(corners({{a.car.north, a.car.east}, {a.car.north, a.car.east + 100}}), 4);
    wait();
    s = a.now();
    if (talk) std::printf("new way: %.0f of %.0f m, %zu points\n", s.recorded, a.car.way - way0, a.road.line()->points.size());
    NEAR(s.recorded, a.car.way - way0, 12);

    // The phone is turned in the holder: zero is forgotten, the way stays.
    SlamSetup other;
    other.lens_height = 1.4f;
    a.stand(3);
    a.road.reset(other);
    a.stand(2);
    wait();
    s = a.now();
    packOffRoad(s, flat);
    CHECK(std::isnan(flat[OR_HEADING]) && std::isnan(a.road.line()->car_heading));
    CHECK(!s.tilt.zeroed && !a.road.zero().set && s.recorded > 70);
    keep();
    CHECK(!s.going_back);
    a.road.goBack(true);
    CHECK(a.now().going_back);
    a.road.stop(true);
    CHECK(!a.road.at(a.car.t, s) && std::filesystem::exists(kFile));
    CHECK(a.road.line()->points.size() > 30);
    // Learned while standing, although SLAM never ran.
    const Vec3 offset = a.road.setup().gyro_offset;
    CHECK(std::hypot(static_cast<double>(offset.x) - 0.004, static_cast<double>(offset.y) + 0.003, static_cast<double>(offset.z) - 0.006) < 0.002);

    OffRoadConfig next = config(step_by_step);      // the app was closed on the way
    next.same_drive = true;
    const double climbed = static_cast<double>(s.climbed);
    a.ground += 20;                                 // what was driven without the mode, nobody knows
    CHECK(a.road.start(next));
    a.stand(2);
    wait();
    s = a.now();
    CHECK(s.recorded > 70 && s.going_back);         // the driver has not taken it back
    NEAR(static_cast<double>(s.climbed), climbed, 2);           // and not from zero again, while the distance counts on
    a.road.stop(false);
    CHECK(!std::filesystem::exists(kFile));
    return bits;
}

bool sameBits(const std::vector<double>& a, const std::vector<double>& b) { return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0; }

void packet() {
    double p[OR_SIZE];
    packOffRoad(OffRoadState(), p);
    CHECK(p[OR_VERSION] == kOffRoadVersion && p[OR_SLAM_STATE] == 0 && p[OR_WAY_STATE] == 0 && p[OR_PLACE_KNOWN] == 0 && p[OR_ESTIMATED] == 1);
    for (const int i : {OR_SIDE, OR_NOSE, OR_TILT_SIGMA, OR_SPEED, OR_ARROW, OR_LEFT, OR_LAT, OR_LON, OR_HEADING, OR_CLIMBED, OR_SIZE_SIGMA, OR_BEND, OR_GROUND_PER_SECOND}) CHECK(std::isnan(p[i]));
    OffRoadState s;
    s.t = 12.5;
    s.tilt = {12.5, 0.1f, -0.2f, 0.01f, true};
    s.pose.state = SlamState::TRACKING; s.pose.piece = 3; s.pose.points = 77; s.pose.sliding = true;
    s.speed = 4; s.speed_sigma = 0.2f; s.standing = true;
    s.way = {WayState::ON_WAY, 0.5f, 0.1f, 123, -2, 1.5f, 0.9f, 40, false};
    s.place = {47.1, 11.2, 800, 1, 4, 0.05f, true, false};
    s.recorded = 456; s.going_back = true; s.climbed = -7; s.climbed_known = true; s.ground_ready = true; s.ground_per_second = 2.5f;
    packOffRoad(s, p);
    for (int i = 0; i < OR_SIZE; ++i) if (i != OR_SIZE_SIGMA) CHECK(!std::isnan(p[i]));
    CHECK(p[OR_TIME] == 12.5 && p[OR_SIDE] == static_cast<double>(0.1f) && p[OR_ZEROED] == 1 && p[OR_SLAM_STATE] == 2 && p[OR_PIECE] == 3 && p[OR_SPEED] == 4 && p[OR_STANDING] == 1 && p[OR_SLIDING] == 1 && p[OR_POINTS] == 77);
    CHECK(p[OR_WAY_STATE] == 2 && p[OR_ARROW] == 0.5 && p[OR_LEFT] == 123 && p[OR_ASIDE] == -2 && p[OR_BEND_IN] == 40 && p[OR_RECORDED] == 456 && p[OR_GOING_BACK] == 1 && p[OR_LAT] == 47.1 && p[OR_CLIMBED] == -7 && p[OR_ESTIMATED] == 0);
    for (const float sigma : {0.5f, 3.1416f, kInf, NAN}) {          // no direction that nobody knows
        OffRoadState lost = s;
        lost.place.heading_sigma = sigma;
        packOffRoad(lost, p);
        CHECK(std::isnan(p[OR_HEADING]) && p[OR_LAT] == 47.1);
    }
    for (const WayState w : {WayState::UNSURE, WayState::ARRIVED, WayState::FORWARD, WayState::EMPTY}) {        // no arrow that means nothing
        s.way.state = w;
        packOffRoad(s, p);
        CHECK(std::isnan(p[OR_ARROW]) && std::isnan(p[OR_BEND]));
    }

    SlamSetup a, b;
    TiltZero y, z;
    a.clock_offset = 0.03f; a.turn = {0.01f, -0.02f, 0.03f}; a.gyro_offset = {0.001f, 0.002f, -0.003f}; a.accel_size = 1.01f; a.lens_height = 1.5f;
    y = {0.1f, -0.2f, 0.3f, true};
    float kept[kOffRoadKept];
    keepOffRoad(a, y, kept);
    CHECK(takeOffRoad(kept, kOffRoadKept, b, z));
    CHECK(b.clock_offset == a.clock_offset && b.turn.z == a.turn.z && b.gyro_offset.y == a.gyro_offset.y && b.accel_size == a.accel_size && b.lens_height == a.lens_height && b.lens_height_sigma == kInf);
    CHECK(z.side == y.side && z.nose == y.nose && z.yaw == y.yaw && z.set);
    CHECK(!takeOffRoad(kept, kOffRoadKept - 1, b, z) && !takeOffRoad(nullptr, kOffRoadKept, b, z));
    for (int i = 0; i < kOffRoadKept; ++i) for (const float bad : {NAN, 1e9f, -1e9f}) {
        float broken[kOffRoadKept];
        std::copy(kept, kept + kOffRoadKept, broken);
        broken[i] = bad;
        const SlamSetup before = b;
        if (i == 10 && bad > 0) continue;           // a very uncertain height is allowed
        CHECK(!takeOffRoad(broken, kOffRoadKept, b, z));
        CHECK(b.clock_offset == before.clock_offset && b.accel_size == before.accel_size);
    }
}

void height() {
    std::mt19937 rng(5);
    std::normal_distribution<double> g;
    offroad::Climb c, no_air;
    double wander = 5, worst = 0, worst_gps = 0;
    CHECK(!c.known());
    for (int i = 0; i < 72000; ++i) {               // two hours, 60 m up and down, the weather changes by 8 m per hour
        const double t = 0.1 * i, up = 30 - 30 * std::cos(t / 600);
        if (i % 10 == 0) {
            wander = 0.99 * wander + 5 * 0.141 * g(rng);
            GpsFix f;
            f.t = t; f.lat = 47; f.lon = 11; f.altitude = static_cast<float>(800 + up + wander); f.has_altitude = true; f.accuracy = 5;
            c.gps(f);
            no_air.gps(f);
        }
        const double shown = 800 + up + 8 * t / 3600 + 0.3 * g(rng);
        c.pressure(t, 1013.25 * std::pow(1 - shown / 44330, 5.2553));
        worst = std::max(worst, std::fabs(c.up() - up));
        worst_gps = std::max(worst_gps, std::fabs(no_air.up() - up));
    }
    std::printf("height over two hours: off by at most %.1f m, without barometer %.1f m\n", worst, worst_gps);
    CHECK(worst < 10 && c.known() && no_air.known());
    const double before = c.up();
    c.pressure(1e6, 950);                           // hours later
    NEAR(c.up(), before, 0.01);
    c.pressure(1e6 + 1, NAN);
    c.pressure(1e6 + 1, -4);
    NEAR(c.up(), before, 0.01);
    c.restart();
    CHECK(!c.known());
    c.restart(12);
    c.pressure(1, 950);
    NEAR(c.up(), 12, 0.01);
}

void notStarted() {
    OffRoad o;
    OffRoadState s;
    o.accel(1, {0, 0, -9.81f}); o.gyro(1, {}); o.gps({}); o.pressure(1, 1000); o.setTier(0); o.goBack(true); o.goBack(false); o.newWay(); o.look({}, 0); o.reset({}); o.stop(true);
    CHECK(!o.at(1, s) && !o.offer({}, 0, 0) && !o.wantsImage(1) && !o.zeroNow(1) && o.line()->points.empty() && !o.terrain() && !o.zero().set);
    OffRoadConfig c;                                // no file, no network
    c.ground_model = "/no/such/model.tflite";
    c.way_file = "/no/such/folder/a.way";
    CHECK(o.start(c));
    for (int i = 0; i < 400; ++i) { const double t = 1 + 0.005 * i; o.accel(t, {0.1f, 0, -9.8f}); o.gyro(t, {}); }
    o.accel(NAN, {}); o.gyro(3, {NAN, 0, 0});
    CHECK(o.at(3, s) && std::isfinite(s.tilt.sigma));
    for (int i = 0; i < 20; ++i) { CHECK(o.start(c)); o.accel(4 + i, {0, 0, -9.81f}); if (i % 2) o.stop(i % 4 == 1); }
    SlamSetup learned;
    learned.lens_height = 1.3f;
    o.reset(learned);
    CHECK(o.setup().lens_height == 1.3f);
}

} // namespace

int main() {
    const auto once = wholeDrive(true, true), twice = wholeDrive(true, false);
    CHECK(sameBits(once, twice));
    wholeDrive(false, true);                        // with threads
    packet();
    height();
    notStarted();
    return REPORT();
}
