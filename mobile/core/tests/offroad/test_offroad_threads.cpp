/// Every call from several threads at once, for MILES_SECONDS (3 if not set). Meant for the sanitizers; without them it finds dead locks.
#include "check.hpp"
#include "miles/offroad.hpp"
#include "offroad/ways.hpp"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <thread>

using namespace ways;

int main() {
    const char* wanted = std::getenv("MILES_SECONDS");
    const double seconds = wanted ? std::atof(wanted) : 3;
    const std::string file = "test_offroad_threads.way";
    std::filesystem::remove(file);
    OffRoadConfig config;
    config.way_file = file;
    OffRoad road;
    CHECK(road.start(config));
    std::atomic<bool> end{false};
    std::atomic<long> samples{0}, looks{0}, starts{0};
    std::atomic<double> now{100};
    const auto pause = [](int us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); };

    std::vector<std::thread> threads;
    threads.emplace_back([&] {                      // gyroscope, leads the clock: the drive runs 20 times as fast as a real one
        Car car(1);
        for (long n = 0; !end; ++n) {
            car.step(4, 0.3 * std::sin(0.3 * car.t));
            road.gyro(car.t, car.rate());
            now = car.t;
            ++samples;
            if (n % 4 == 0) pause(1000);
        }
    });
    threads.emplace_back([&] { Car car(2); double last = 0; while (!end) { const double t = now; if (t <= last) { pause(100); continue; } last = t; car.step(4, 0); road.accel(t, car.force()); } });
    threads.emplace_back([&] {
        Car car(3);
        for (long n = 0; !end; ++n) {
            for (int i = 0; i < 200; ++i) car.step(4, 0.3 * std::sin(0.3 * car.t));
            GpsFix f = car.fix();
            f.t = now;
            road.gps(f);
            road.pressure(now, 950);
            pause(20000);
        }
    });
    threads.emplace_back([&] {                      // vision
        std::vector<uint8_t> bytes(320 * 240 * 2, 100);
        for (long n = 0; !end; ++n) {
            Picture p;
            p.t = now;
            p.width = 320; p.height = 240; p.cam.width = 320; p.cam.height = 240; p.cam.fx = p.cam.fy = 250; p.cam.cx = 160; p.cam.cy = 120;
            p.y = bytes.data(); p.u = p.v = p.y + 320 * 240; p.y_stride = 320; p.uv_stride = 160;
            road.offer(p, 0.01f, 0.02f);
            if (road.wantsImage(p.t) || n % 50 == 0) { Image i; i.t = p.t; i.cam = p.cam; i.rgb.assign(320 * 240 * 3, 90); i.gray.assign(320 * 240, 90); road.look(i, 120); }
            pause(2500);
        }
    });
    for (int k = 0; k < 2; ++k) threads.emplace_back([&] {                  // screen
        while (!end) {
            OffRoadState s;
            if (road.at(now, s)) { double p[OR_SIZE]; packOffRoad(s, p); }
            const auto l = road.line();
            if (l) for (const uint32_t i : l->home) if (i >= l->points.size()) { CHECK(false); break; }
            (void)road.terrain(); (void)road.setup(); (void)road.zero();
            ++looks;
            pause(3000);
        }
    });
    threads.emplace_back([&] { for (int n = 0; !end; ++n) { road.goBack(n % 3 == 0); road.zeroNow(now); road.setTier(n % 3); if (n % 40 == 39) road.newWay(); pause(25000); } });

    const auto begin = std::chrono::steady_clock::now();
    for (int n = 0; std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count() < seconds; ++n) {
        pause(150000);
        if (n % 3 == 0) road.reset({});
        if (n % 5 == 4) { road.stop(n % 10 == 4); pause(5000); }
        if (n % 5 == 4 || n % 7 == 6) { CHECK(road.start(config)); ++starts; }
    }
    end = true;
    for (std::thread& t : threads) t.join();
    road.stop(false);
    std::printf("%.0f s, %ld samples, %ld looks of the screen, %ld starts\n", seconds, samples.load(), looks.load(), starts.load());
    CHECK(samples > 1000 && looks > 50 && starts > 1);
    std::filesystem::remove(file);
    return REPORT();
}
