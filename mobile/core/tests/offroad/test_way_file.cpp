/// The way on the disk: cut off anywhere, full disk, nonsense, 50 km, and ways with branches.
#include "check.hpp"
#include "offroad/way_file.hpp"
#include "miles/way_back.hpp"
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sys/resource.h>
#include <random>

using namespace miles;
using namespace miles::offroad;
namespace fs = std::filesystem;

namespace {

const std::string kPath = "test_way_file.way", kCopy = "test_way_file_cut.way";

Mark made(int i) {
    Mark m;
    m.p.x = static_cast<float>(2 * i); m.p.y = static_cast<float>(10 * std::sin(0.05 * i)); m.p.down = -0.1f * static_cast<float>(i);
    m.p.sigma = 0.01f * static_cast<float>(i); m.p.side = 0.1f; m.p.nose = -0.05f;
    m.p.estimated = i % 3 == 0; m.p.gap = i % 17 == 16;
    m.driven = 2.1f * static_cast<float>(i); m.fix = i % 5 ? 3.3f : kInf; m.alone = i % 2;
    m.before = i % 40 == 39 ? i / 2 : i - 1;        // a branch now and then
    return m;
}
bool near(float a, float b, float off) { return std::fabs(a - b) <= off; }
bool same(const Mark& a, const Mark& b) {
    return a.p.x == b.p.x && a.p.y == b.p.y && a.p.down == b.p.down && near(a.p.sigma, b.p.sigma, 0.02f) && near(a.p.side, b.p.side, 1e-3f) && near(a.p.nose, b.p.nose, 1e-3f) && a.p.estimated == b.p.estimated &&
           a.p.gap == b.p.gap && near(a.driven, b.driven, 0.01f) && (a.fix == b.fix || near(a.fix, b.fix, 0.02f)) && a.alone == b.alone && a.before == b.before;
}
void write(int points, bool map_first) {
    fs::remove(kPath);
    WayFile f;
    std::vector<Mark> marks;
    WayOnMap place;
    CHECK(f.open(kPath, marks, place) && marks.empty() && !place.known);
    place.known = true;
    place.map.begin(47.5, 11.25);
    place.way = {0.5, 3, -4};
    place.altitude = 812.5f;
    if (map_first) f.add(place);
    for (int i = 0; i < points; ++i) { f.add(made(i)); if (!map_first && i == points / 2) f.add(place); }
    f.close(true);
}
std::string bytes(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
void put(const std::string& p, const std::string& b) { std::ofstream f(p, std::ios::binary | std::ios::trunc); f.write(b.data(), static_cast<std::streamsize>(b.size())); }

void cutAnywhere() {
    write(200, false);
    const std::string all = bytes(kPath);
    CHECK(all.size() == 40 * 202);
    bool fine = true, goes_on = true;
    for (size_t cut = 0; cut <= 200; ++cut) {
        put(kCopy, all.substr(0, all.size() - cut));
        std::vector<Mark> marks;
        WayOnMap place;
        {
            WayFile f;
            CHECK(f.open(kCopy, marks, place));
            const size_t whole = 200 - (cut + 39) / 40;
            fine = fine && marks.size() == whole && place.known && place.map.lat == 47.5 && place.way.turn == 0.5;
            for (size_t i = 0; i < marks.size(); ++i) fine = fine && same(marks[i], made(static_cast<int>(i)));
            Mark next = made(static_cast<int>(marks.size()));
            f.add(next);
        }
        const size_t before = marks.size();
        WayFile f;
        CHECK(f.open(kCopy, marks, place));
        goes_on = goes_on && marks.size() == before + 1 && same(marks.back(), made(static_cast<int>(before)));
    }
    std::printf("cut at each of the last 200 bytes: %s, goes on afterwards: %s\n", fine ? "whole points read" : "WRONG", goes_on ? "yes" : "NO");
    CHECK(fine && goes_on);
}

void nonsense() {
    write(100, true);
    const std::string all = bytes(kPath);
    std::mt19937 rng(1);
    for (int k = 0; k < 400; ++k) {                 // one broken byte anywhere, or a file of noise
        std::string b = all;
        if (k % 4 == 3) for (char& c : b) c = static_cast<char>(rng());
        else b[rng() % b.size()] ^= static_cast<char>(1 + rng() % 255);
        put(kCopy, b);
        WayMemory w;
        w.open(kCopy);
        const auto l = w.line();
        CHECK(l->points.size() <= 101);
        SlamPose p;
        p.t = 1; p.state = SlamState::TRACKING; p.heading_sigma = 0.1f;
        for (int i = 0; i < 50; ++i) { p.t += 0.1; p.place[0] += 1; p.way += 1; w.add(p); }
        w.goBack(true);
        const WayGuide g = w.guide(p);
        CHECK(std::isfinite(g.left) && std::isfinite(g.arrow));
    }
    std::vector<Mark> marks;
    WayOnMap place;
    WayFile f;
    CHECK(!f.open("/no/such/folder/way", marks, place));
    f.add(made(0));                                 // must not fail
    WayMemory w;
    CHECK(!w.open("/no/such/folder/way"));
}

void fullDisk() {
    fs::remove(kPath);
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    rlimit small{40 * 60 + 13, old.rlim_max};       // in the middle of a record
    WayFile f;
    std::vector<Mark> marks;
    WayOnMap place;
    CHECK(f.open(kPath, marks, place));
    setrlimit(RLIMIT_FSIZE, &small);
    for (int i = 0; i < 300; ++i) f.add(made(i));
    const size_t stopped = fs::file_size(kPath);
    setrlimit(RLIMIT_FSIZE, &old);
    for (int i = 300; i < 400; ++i) f.add(made(i)); // there is room again: nothing may be missing
    f.close(true);
    WayFile again;
    CHECK(again.open(kPath, marks, place));
    bool fine = marks.size() == 400;
    for (size_t i = 0; i < marks.size(); ++i) fine = fine && same(marks[i], made(static_cast<int>(i)));
    std::printf("full disk at %zu bytes, room again later: %zu of 400 points\n", stopped, marks.size());
    CHECK(fine && stopped <= 40 * 60 + 13);
    again.close(true);
    // And it stays full: the app is closed, what is there counts.
    fs::remove(kPath);
    WayFile last;
    CHECK(last.open(kPath, marks, place));
    setrlimit(RLIMIT_FSIZE, &small);
    for (int i = 0; i < 300; ++i) last.add(made(i));
    last.close(true);
    setrlimit(RLIMIT_FSIZE, &old);
    WayFile read;
    CHECK(read.open(kPath, marks, place));
    CHECK(marks.size() == 59);
}

void fiftyKilometres() {
    fs::remove(kPath);
    const int points = 25000;
    {
        WayFile f;
        std::vector<Mark> marks;
        WayOnMap place;
        f.open(kPath, marks, place);
        for (int i = 0; i < points; ++i) {
            Mark m = made(i);
            m.before = i - 1;
            m.p.x = static_cast<float>(900 * std::cos(i * 0.0008)) + static_cast<float>(i % 500);
            m.p.y = static_cast<float>(900 * std::sin(i * 0.0008));
            f.add(m);
        }
    }
    const auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    std::vector<double> times;
    double back = 0;
    for (int k = 0; k < 7; ++k) {
        WayMemory w;
        const double t0 = now();
        CHECK(w.open(kPath));
        times.push_back(now() - t0);
        CHECK(w.line()->points.size() == static_cast<size_t>(points));
        const double t1 = now();
        w.goBack(true);
        back = std::max(back, now() - t1);
    }
    std::sort(times.begin(), times.end());
    std::printf("50 km: %.2f MB, open %.1f ms (middle of 7, this computer), way back built in %.1f ms at most\n", static_cast<double>(fs::file_size(kPath)) / 1e6, times[3], back);
    CHECK(fs::file_size(kPath) < 3000000);
    CHECK(times[3] < 50);
    CHECK(back < 500);
}

int64_t began(const std::string& file) { int64_t t = 0; std::memcpy(&t, file.data() + 12, 8); return t; }

/// What the next start has to know: since when, whether the driver was going back, how high the car was.
void whatWasGoingOn() {
    const auto clock = [] { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); };
    const int64_t t0 = clock();
    write(50, true);
    const int64_t first = began(bytes(kPath));
    CHECK(first >= t0 && first <= clock());
    std::vector<Mark> marks;
    WayOnMap place;
    WayNow now;
    {
        WayFile f;
        CHECK(f.open(kPath, marks, place, now) && !now.back && !now.newest && std::isnan(now.climbed));
        now.back = true; now.climbed = -12.5f; now.end = 44; now.at = 20;
        f.add(now);
        CHECK(fs::file_size(kPath) == 40 * 52);     // noted down, and nobody has waited for the disk
        CHECK(f.save() && fs::file_size(kPath) == 40 * 53);
    }
    {
        WayFile f;
        CHECK(f.open(kPath, marks, place, now) && marks.size() == 50);
        CHECK(now.back && now.climbed == -12.5f && now.end == 44 && now.at == 20 && now.newest);
        Mark m = made(50);
        m.before = 44;
        f.add(m);
        CHECK(f.save());
    }
    CHECK(began(bytes(kPath)) == first);            // the age is that of the way, not of the last drive
    {
        WayFile f;
        CHECK(f.open(kPath, marks, place, now) && marks.size() == 51 && marks[50].before == 44 && now.back && !now.newest);
        f.beginAgain();
        f.add(made(0));
        CHECK(fs::file_size(kPath) > 40 * 53);
        CHECK(f.save() && fs::file_size(kPath) == 80);
    }
    CHECK(began(bytes(kPath)) >= first);
    WayFile f;
    CHECK(f.open(kPath, marks, place, now) && marks.size() == 1 && !now.back && now.end == -1);
}

} // namespace

int main() {
    whatWasGoingOn();
    cutAnywhere();
    nonsense();
    fullDisk();
    fiftyKilometres();
    fs::remove(kPath);
    fs::remove(kCopy);
    return REPORT();
}
