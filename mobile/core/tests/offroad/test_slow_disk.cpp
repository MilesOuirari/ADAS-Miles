/// The disk needs two seconds for one record: flash that tidies up, a card that is nearly full. Nobody but the thread that writes may wait.
#include "check.hpp"
#include "miles/offroad.hpp"
#include "offroad/car.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <dlfcn.h>
#include <filesystem>
#include <thread>

using namespace miles;
using Clock = std::chrono::steady_clock;

namespace {
std::atomic<int> slow{0}, writes{0};
double since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
const char* kFile = "test_slow_disk.way";
}

/// In place of the one of the system.
extern "C" size_t fwrite(const void* p, size_t size, size_t n, FILE* f) {
    static const auto real = reinterpret_cast<size_t (*)(const void*, size_t, size_t, FILE*)>(dlsym(RTLD_NEXT, "fwrite"));
    if (size == 40) { ++writes; if (slow.exchange(0)) std::this_thread::sleep_for(std::chrono::seconds(2)); }
    return real(p, size, n, f);
}

int main() {
    std::filesystem::remove(kFile);
    OffRoad road;
    OffRoadConfig c;
    c.way_file = kFile;
    c.trust_slam = false;
    CHECK(road.start(c));
    car::Car car(1);
    long n = 0;
    const auto step = [&](double v) {
        car.step(v, 0);
        road.gyro(car.t, car.rate());
        road.accel(car.t, car.force());
        if (n++ % 200 == 0) road.gps(car.fix());
    };
    for (int i = 0; i < 600; ++i) step(0);
    for (int i = 0; i < 6000; ++i) { step(5); if (i % 200 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    double look = 0, button = 0;
    slow = 1;
    OffRoadState s;
    const auto begin = Clock::now();
    for (int i = 0; since(begin) < 2500; ++i) {
        for (int k = 0; k < 10; ++k) step(5);
        auto t = Clock::now();
        CHECK(road.at(car.t, s) && road.line());
        look = std::max(look, since(t));
        if (i == 60) { t = Clock::now(); road.goBack(true); road.goBack(false); button = since(t); CHECK(slow == 0); }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::printf("one record takes 2000 ms: the screen waits %.0f ms at most, the button %.0f ms\n", look, button);
    CHECK(writes > 20 && look < 500 && button < 500);
    const size_t points = road.line()->points.size();
    road.stop(true);
    WayMemory again;                                // nothing was lost
    CHECK(again.open(kFile) && again.line()->points.size() == points && points > 100);
    again.close(false);

    // The same while the way begins again.
    CHECK(road.start(c));
    for (int i = 0; i < 4000; ++i) { step(5); if (i % 200 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    slow = 1;
    const auto t = Clock::now();
    road.newWay();
    CHECK(since(t) < 500 && road.line()->points.empty());
    road.stop(true);
    CHECK(again.open(kFile) && again.line()->points.size() < 5);
    again.close(false);
    return REPORT();
}
