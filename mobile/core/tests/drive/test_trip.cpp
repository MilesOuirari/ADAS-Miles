/// Trip file: precision, size, crashes, damage, playback, moments and sharing.

#include "check.hpp"
#include "trip_samples.hpp"
#include "../../src/drive/trip_format.hpp"
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <sys/resource.h>
#include <thread>

using namespace samples;

namespace {

double ms(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}

std::string recorded(const Folder& f, const std::string& name, double seconds, int cars = 3, float noise = 0) {
    const std::string path = f.file(name);
    TripWriter w;
    CHECK(w.open(path, "{\"start\":\"2027-03-04T05:06:07Z\",\"plate\":\"M-AB 123\"}"));
    Drive(cars, noise).record(w, seconds);
    CHECK(w.close());
    return path;
}

void keepsEveryMember(const Folder& f) {
    // One state with every member set to something unusual, stored twice.
    LiveState s;
    s.t = kStart;
    s.demo = true;
    s.ego = {kStart, 33.333f, 0.51f, -3.1f, 2.4f, -0.31f, 0.0125f, -0.0625f, true, true, -33.856784, -151.215297, -12.3f, 5.9f, 7.4f};
    s.pose = {0.123f, -0.0456f, 0.0789f, 1.235f, 0.77f, false};
    const LaneLine l{-1.72f, 0.011f, 1.2e-3f, -5e-6f, 4, 73, 0.85f, true};
    s.lanes.left = s.lanes.right = s.lanes.left2 = s.lanes.right2 = l;
    s.lanes.right2.c0 = 5.41f;
    s.lanes.width = 3.44f; s.lanes.curvature = -0.00321f; s.lanes.valid = true;
    Track o;
    o.id = 4000000001u; o.cls = ObjClass::PERSON; o.score = 0.65f;
    o.x = 23.45f; o.y = -1.23f; o.vx = -8.7f; o.vy = 1.1f; o.ax = -2.4f; o.sigma_x = 1.6f; o.ttc = 2.7f;
    o.width = 0.6f; o.height = 1.75f; o.length = 0.45f; o.age = 12.3f; o.unseen = 0.25f; o.in_path = true;
    o.box = {500, 300, 540, 420};
    s.tracks.push_back(o);
    s.lead_id = o.id; s.headway = 0.7f;
    s.limit = {-1, 0.66f, 1234, true, SignSource::CAMERA};
    s.view = {Sight::REDUCED, SightReason::GLARE};
    s.alert = {AlertKind::PERSON_AHEAD, AlertLevel::CRITICAL, 4000000002u, kStart - 0.5, o.id};
    s.perf = {14.5f, 82, 2};

    const std::string path = f.file("members");
    TripWriter w;
    CHECK(w.open(path, "{\"a\":1}"));
    w.state(s);
    s.t += 0.1;
    w.state(s);
    CHECK(w.close());
    TripReader r;
    CHECK(r.open(path));
    CHECK(r.info() == "{\"a\":1}");
    LiveState q;
    CHECK(r.stateAt(0, q));
    CHECK(q.demo && q.t == 0);
    NEAR(q.ego.speed, 33.333, 0.006); NEAR(q.ego.speed_sigma, 0.51, 0.011); NEAR(q.ego.accel, -3.1, 0.026);
    NEAR(q.ego.lateral, 2.4, 0.026); NEAR(q.ego.yaw_rate, -0.31, 0.0006); NEAR(q.ego.pitch_offset, 0.0125, 0.0003);
    NEAR(q.ego.slope, -0.0625, 0.0003); CHECK(q.ego.slope_valid && q.ego.gps_ok);
    NEAR(q.ego.lat, -33.856784, 6e-7); NEAR(q.ego.lon, -151.215297, 6e-7);
    NEAR(q.ego.altitude, -12.3, 0.06); NEAR(q.ego.heading, 5.9, 0.0006); NEAR(q.ego.gps_accuracy, 7.4, 0.11);
    NEAR(q.pose.pitch, 0.123, 6e-5); NEAR(q.pose.yaw, -0.0456, 6e-5); NEAR(q.pose.roll, 0.0789, 6e-5);
    NEAR(q.pose.height, 1.235, 0.003); NEAR(q.pose.progress, 0.77, 0.006); CHECK(!q.pose.valid);
    for (const LaneLine* k : {&q.lanes.left, &q.lanes.right, &q.lanes.left2, &q.lanes.right2}) {
        NEAR(k->c0, k == &q.lanes.right2 ? 5.41 : -1.72, 0.006); NEAR(k->c1, 0.011, 0.0006);
        NEAR(k->c2, 1.2e-3, 2.1e-5); NEAR(k->c3, -5e-6, 6e-7);
        NEAR(k->x_begin, 4, 0.5); NEAR(k->x_end, 73, 0.5); NEAR(k->confidence, 0.85, 0.026); CHECK(k->dashed);
    }
    NEAR(q.lanes.width, 3.44, 0.011); NEAR(q.lanes.curvature, -0.00321, 6e-6); CHECK(q.lanes.valid);
    CHECK(q.tracks.size() == 1);
    if (q.tracks.size() == 1) {
        const Track& p = q.tracks[0];
        CHECK(p.id == 4000000001u && p.cls == ObjClass::PERSON && p.in_path && !p.reliable);
        NEAR(p.score, 0.65, 0.026); NEAR(p.x, 23.45, 0.026); NEAR(p.y, -1.23, 0.011); NEAR(p.vx, -8.7, 0.051);
        NEAR(p.vy, 1.1, 0.051); NEAR(p.ax, -2.4, 0.11); NEAR(p.sigma_x, 1.6, 0.11); NEAR(p.ttc, 2.7, 0.03);
        NEAR(p.width, 0.6, 0.026); NEAR(p.height, 1.75, 0.026); NEAR(p.length, 0.45, 0.026);
        NEAR(p.age, 12.3, 0.051); NEAR(p.unseen, 0.25, 0.026);
        NEAR(p.box.x0, 500, 1); NEAR(p.box.y0, 300, 1); NEAR(p.box.x1, 540, 1); NEAR(p.box.y1, 420, 1);
    }
    CHECK(q.lead_id == 4000000001u && q.lead()); NEAR(q.headway, 0.7, 0.011);
    CHECK(q.limit.kmh == -1 && q.limit.wet_only && q.limit.source == SignSource::CAMERA);
    NEAR(q.limit.confidence, 0.66, 0.011); NEAR(q.limit.distance, 1234, 0.5);
    CHECK(q.view.sight == Sight::REDUCED && q.view.reason == SightReason::GLARE);
    CHECK(q.alert.kind == AlertKind::PERSON_AHEAD && q.alert.level == AlertLevel::CRITICAL);
    CHECK(q.alert.serial == 4000000002u && q.alert.track == 4000000001u); NEAR(q.alert.since, -0.5, 0.0006);
    NEAR(q.perf.vision_fps, 14.5, 0.26); NEAR(q.perf.latency_ms, 82, 1.01); CHECK(q.perf.tier == 2);
}

void unknownStaysUnknown(const Folder& f) {
    const std::string path = f.file("unknown");
    LiveState s;
    s.t = 5;
    s.tracks.resize(1);
    s.tracks[0].id = 1;
    TripWriter w;
    CHECK(w.open(path, ""));
    w.state(s);
    s.t = 5.1; s.ego.speed_sigma = 0.4f; s.ego.speed = std::nanf(""); s.lanes.curvature = kInf;     // rubbish becomes 0
    s.tracks[0].x = std::nanf("");
    w.state(s);
    s.t = 5.2; s.ego.speed_sigma = kInf;
    w.state(s);
    CHECK(w.close());
    TripReader r;
    CHECK(r.open(path));
    LiveState q;
    CHECK(r.stateAt(0, q));
    CHECK(std::isinf(q.ego.speed_sigma) && std::isinf(q.ego.gps_accuracy) && std::isinf(q.headway));
    CHECK(q.tracks.size() == 1 && std::isinf(q.tracks[0].ttc) && std::isinf(q.tracks[0].sigma_x));
    CHECK(r.stateAt(0.1, q));
    NEAR(q.ego.speed_sigma, 0.4, 0.011);
    CHECK(q.ego.speed == 0 && q.lanes.curvature == 0 && q.tracks[0].x == 0);
    CHECK(r.stateAt(0.2, q) && std::isinf(q.ego.speed_sigma));
}

void staysSmallAndQuick(const Folder& f) {
    const std::string path = f.file("hour");
    TripWriter w;
    CHECK(w.open(path, "{}"));
    Drive drive(8);
    auto a = std::chrono::steady_clock::now();
    drive.record(w, 3600, 10);
    CHECK(w.close());
    const double megabytes = static_cast<double>(std::filesystem::file_size(path)) / 1e6;
    std::printf("one hour, 8 road users: %.2f MB, written in %.0f ms\n", megabytes, ms(a));
    CHECK(megabytes < 3.0);
    TripReader r;
    a = std::chrono::steady_clock::now();
    CHECK(r.open(path));
    const double open = ms(a);
    NEAR(r.duration(), 3599.9, 0.01);
    LiveState q;
    std::vector<double> seek;
    for (int i = 0; i < 200; ++i) {              // far jumps: a chunk each time
        const double t = std::fmod(i * 1234.5, 3599);
        a = std::chrono::steady_clock::now();
        CHECK(r.stateAt(t, q));
        seek.push_back(ms(a));
        NEAR(q.t, t, 1e-9);
        CHECK(q.tracks.size() == 8);
    }
    std::sort(seek.begin(), seek.end());
    CHECK(seek[seek.size() / 2] < 5);
    a = std::chrono::steady_clock::now();
    for (int i = 0; i < 6000; ++i) r.stateAt(100 + i / 60.0, q);
    std::printf("open %.0f ms, jump %.2f ms (slowest %.2f), picture at 60 per second %.3f ms\n", open, seek[seek.size() / 2], seek.back(), ms(a) / 6000);
}

void survivesCrash(const Folder& f) {
    const std::string path = f.file("crash"), copy = f.file("crash_copy");
    TripWriter w;
    CHECK(w.open(path, "{}"));
    Drive drive(3);
    double worst = 0;
    for (double t = 0.1; t < 12; t += 0.1) {     // the app dies at this moment
        drive.record(w, t, 30, t - 0.1);
        TripReader r;
        if (r.open(path)) worst = std::max(worst, t - static_cast<double>(r.duration()));
        else worst = std::max(worst, t);
    }
    std::printf("lost by a crash: up to %.2f s\n", worst);
    CHECK(worst <= 1.8);
    CHECK(w.close());

    // Power fails in the middle of writing: any length of the file must work.
    const std::string all = readAll(path);
    TripReader whole;
    CHECK(whole.open(path));
    float last = -1;
    for (size_t n = 0; n <= all.size(); n += n < 300 ? 1 : 37) {
        writeAll(copy, all.substr(0, n));
        TripReader r;
        LiveState q;
        const float d = r.open(copy) ? r.duration() : -1;
        CHECK(d >= last && d <= whole.duration());
        CHECK(r.stateAt(0, q) == (d >= 0));
        last = d;
    }
}

void stopsAtDamage(const Folder& f) {
    const std::string path = recorded(f, "good", 30), copy = f.file("damaged");
    const std::string all = readAll(path);
    TripReader whole;
    CHECK(whole.open(path));
    for (double share : {0.2, 0.5, 0.9}) {
        std::string bad = all;
        const size_t at = static_cast<size_t>(share * static_cast<double>(bad.size()));
        bad[at] = static_cast<char>(bad[at] ^ 0x10);
        writeAll(copy, bad);
        TripReader r;
        CHECK(r.open(copy));
        NEAR(r.duration(), share * 30, 2.5);
        LiveState a, b;
        const double t = r.duration();
        CHECK(r.stateAt(t, a) && whole.stateAt(t, b));
        NEAR(a.ego.speed, b.ego.speed, 1e-4);
    }
    for (size_t i = 0; i < kTripHeaderSize; ++i) {       // every byte of the header counts
        std::string bad = all;
        bad[i] = static_cast<char>(bad[i] ^ 1);
        writeAll(copy, bad);
        CHECK(!TripReader().open(copy));
    }
    // A file of a later version is refused, an unknown kind of chunk skipped.
    std::string later = all;
    later[8] = 2;
    const uint32_t crc = crc32(reinterpret_cast<const uint8_t*>(later.data()), 12);
    for (size_t i = 0; i < 4; ++i) later[12 + i] = static_cast<char>(crc >> (8 * i));
    writeAll(copy, later);
    CHECK(!TripReader().open(copy));
    const size_t info_end = kTripHeaderSize + kChunkHeadSize + whole.info().size();
    Bytes extra;
    appendChunk(extra, static_cast<ChunkType>('Z'), 7, 9, {1, 2, 3});
    writeAll(copy, all.substr(0, info_end) + std::string(extra.begin(), extra.end()) + all.substr(info_end));
    TripReader r;
    CHECK(r.open(copy));
    NEAR(r.duration(), whole.duration(), 1e-6);

    CHECK(!TripReader().open(f.file("missing")));
    CHECK(!TripReader().open(f.path.string()));
    writeAll(copy, "");
    CHECK(!TripReader().open(copy));
}

void playsAtAnyRate(const Folder& f) {
    const std::string path = recorded(f, "play", 20);
    TripReader r;
    CHECK(r.open(path));
    Drive truth(3, 0);
    LiveState q;
    for (double rate : {7.0, 60.0, 144.0}) {
        double worst_x = 0, worst_speed = 0, before = -1;
        for (int i = 0; i < static_cast<int>(19 * rate); ++i) {
            const double t = i / rate;
            CHECK(r.stateAt(t, q) && q.tracks.size() == 3);
            const LiveState s = truth.at(t);
            for (size_t k = 0; k < q.tracks.size(); ++k) worst_x = std::max(worst_x, std::fabs(static_cast<double>(q.tracks[k].x - s.tracks[k].x)));
            worst_speed = std::max(worst_speed, std::fabs(static_cast<double>(q.ego.speed - s.ego.speed)));
            NEAR(q.ego.lat, s.ego.lat, 2e-6);
            CHECK(q.t > before);
            before = q.t;
        }
        CHECK(worst_x < 0.04);
        CHECK(worst_speed < 0.02);
    }
    // Before the start and behind the end the picture stands still.
    CHECK(r.stateAt(-5, q) && q.t == 0);
    CHECK(r.stateAt(1e9, q));
    NEAR(q.t, r.duration(), 1e-4);
    CHECK(!r.stateAt(std::nan(""), q));
    CHECK(!TripReader().stateAt(0, q));
}

LiveState simple(double t) { LiveState s; s.t = t; s.ego.speed_sigma = 0.1f; return s; }

void turnsTheShortWay(const Folder& f) {
    const std::string path = f.file("angles");
    TripWriter w;
    CHECK(w.open(path, ""));
    LiveState s = simple(100);
    s.ego.heading = 6.2f;                        // 355 degrees, then 5 degrees
    w.state(s);
    s.t = 100.1; s.ego.heading = 0.1f;
    w.state(s);
    s.t = 100.2; s.ego.heading = -3.1f;          // the other convention
    w.state(s);
    s.t = 100.3; s.ego.heading = 3.1f;
    w.state(s);
    w.close();
    TripReader r;
    LiveState q;
    CHECK(r.open(path) && r.stateAt(0.05, q));
    NEAR(std::remainder(q.ego.heading - 0.0084, 2 * M_PI), 0, 0.002);
    CHECK(q.ego.heading >= 0 && q.ego.heading < 6.2832);
    CHECK(r.stateAt(0.25, q));
    NEAR(std::fabs(q.ego.heading), M_PI, 0.002);
}

void roadUsersComeAndGo(const Folder& f) {
    const std::string path = f.file("come_and_go");
    TripWriter w;
    CHECK(w.open(path, ""));
    LiveState s = simple(0);
    auto car = [](uint32_t id, float x, float vx) { Track o; o.id = id; o.x = x; o.vx = vx; return o; };
    s.tracks = {car(1, 10, 2), car(2, 20, -10)};
    s.lead_id = 2;
    w.state(s);
    s.t = 0.1;                                   // 2 is gone, 3 is new and nearest
    s.tracks = {car(3, 5, 10), car(1, 10.2f, 2)};
    s.lead_id = 3;
    w.state(s);
    w.close();
    TripReader r;
    LiveState q;
    CHECK(r.open(path) && r.stateAt(0.04, q));
    CHECK(q.tracks.size() == 2 && q.lead() && q.lead()->id == 2);
    if (q.tracks.size() == 2) { NEAR(q.tracks[0].x, 10.08, 0.03); NEAR(q.tracks[1].x, 19.6, 0.03); }
    CHECK(r.stateAt(0.06, q));
    CHECK(q.tracks.size() == 2 && q.lead() && q.lead()->id == 3);
    if (q.tracks.size() == 2) { NEAR(q.tracks[0].x, 4.6, 0.03); NEAR(q.tracks[1].x, 10.12, 0.03); }
}

void linesDoNotSweep(const Folder& f) {
    const std::string path = f.file("lines");
    TripWriter w;
    CHECK(w.open(path, ""));
    LiveState s = simple(0);
    s.lanes.left.confidence = s.lanes.right.confidence = 1;
    s.lanes.left.c0 = -0.1f; s.lanes.right.c0 = 3.4f;
    w.state(s);
    s.t = 0.1; s.lanes.left.c0 = -3.4f; s.lanes.right.c0 = 0.1f;     // changed to the left lane
    w.state(s);
    w.close();
    TripReader r;
    LiveState q;
    CHECK(r.open(path) && r.stateAt(0.03, q));
    NEAR(q.lanes.left.c0, -0.1, 0.01);
    CHECK(r.stateAt(0.07, q));
    NEAR(q.lanes.left.c0, -3.4, 0.01);
}

void showsNothingInPauses(const Folder& f) {
    const std::string path = f.file("pause");
    TripWriter w;
    CHECK(w.open(path, ""));
    LiveState s = simple(0);
    s.tracks.resize(1);
    s.tracks[0].id = 9;
    w.state(s);
    s.t = 0.1;
    w.state(s);
    s.t = 60;
    w.state(s);
    s.t = 60 - 5;                                // clock went back: ignored
    w.state(s);
    w.close();
    TripReader r;
    LiveState q;
    CHECK(r.open(path) && r.stateAt(30, q));
    NEAR(r.duration(), 60, 1e-3);
    CHECK(q.tracks.empty() && std::isinf(q.ego.speed_sigma) && q.view.sight == Sight::BLIND);
    CHECK(r.stateAt(60, q) && q.tracks.size() == 1);
}

void marksMoments(const Folder& f) {
    const std::string path = f.file("moments");
    TripWriter w;
    CHECK(w.open(path, ""));
    auto alert = [&](LiveState& s, AlertKind k, AlertLevel l, uint32_t serial) { s.alert.kind = k; s.alert.level = l; s.alert.serial = serial; };
    for (int i = 0; i < 60 * 20; ++i) {
        LiveState s = simple(7 + i / 60.0);
        const double t = i / 60.0;
        if (t < 1) alert(s, AlertKind::LIMITED_VIEW, AlertLevel::INFO, 3);              // already there at the start
        else if (i == 5 * 60 + 2) alert(s, AlertKind::SPEEDING, AlertLevel::INFO, 4);   // one picture only
        else if (t >= 9 && t < 10) alert(s, AlertKind::CLOSING_IN, AlertLevel::CAUTION, 5);
        else if (t >= 10 && t < 11) alert(s, AlertKind::CLOSING_IN, AlertLevel::CRITICAL, 6);
        else if (t >= 11 && t < 12) alert(s, AlertKind::TOO_CLOSE, AlertLevel::CAUTION, 7);
        w.state(s);
    }
    w.close();
    TripReader r;
    CHECK(r.open(path));
    const auto m = r.moments();
    CHECK(m.size() == 4);
    if (m.size() == 4) {
        CHECK(m[0].kind == AlertKind::LIMITED_VIEW); NEAR(m[0].t, 0, 1e-3);
        CHECK(m[1].kind == AlertKind::SPEEDING);     NEAR(m[1].t, 5.033, 0.002);
        CHECK(m[2].kind == AlertKind::CLOSING_IN);   NEAR(m[2].t, 9, 0.02);
        CHECK(m[3].kind == AlertKind::TOO_CLOSE);    NEAR(m[3].t, 11, 0.02);
    }
    const std::string part = f.file("moments_part");
    CHECK(TripReader::exportCopy(path, part, false, 4, 9.5f) && r.open(part));
    const auto n = r.moments();
    CHECK(n.size() == 2);
    if (n.size() == 2) { NEAR(n[0].t, 1.033, 0.06); NEAR(n[1].t, 5, 0.06); }
}

/// All sensor samples in the file.
TripBlock sensorsOf(const std::string& path) {
    const std::string all = readAll(path);
    const uint8_t* p = reinterpret_cast<const uint8_t*>(all.data());
    TripBlock sum;
    for (size_t at = kTripHeaderSize; at + kChunkHeadSize <= all.size();) {
        const ChunkHead h = readChunkHead(p + at);
        at += kChunkHeadSize;
        TripBlock b;
        if (h.type == CHUNK_SENSORS && decodeSensors(Bytes(p + at, p + at + h.size), h, b)) {
            sum.imu.insert(sum.imu.end(), b.imu.begin(), b.imu.end());
            sum.gps.insert(sum.gps.end(), b.gps.begin(), b.gps.end());
            sum.pressure.insert(sum.pressure.end(), b.pressure.begin(), b.pressure.end());
        }
        at += h.size;
    }
    return sum;
}

void storesSensors(const Folder& f) {
    const std::string path = f.file("sensors");
    TripWriter w;
    CHECK(w.open(path, ""));
    w.imu(1, {}, {});                            // before the first state: not part of the trip
    for (int i = 0; i <= 1000; ++i) {
        const double t = 50 + i / 100.0;
        if (i % 5 == 0) w.state(simple(t));
        w.imu(t, {static_cast<float>(i % 5), 1, -9.81f}, {0, 0, 0.1f * static_cast<float>(i % 5)});
        if (i % 10 == 0) w.pressure(t, 1000 + static_cast<float>(i) / 1000);
        if (i % 100 == 0) { GpsFix g = Drive::fix(0); g.t = t - 0.3; g.lat += i * 1e-5; g.has_heading = i % 200 == 0; w.gps(g); }
    }
    w.imu(60.001, {std::nanf(""), 0, 0}, {});
    w.pressure(std::nan(""), 1000);
    CHECK(w.close());
    const TripBlock b = sensorsOf(path);
    CHECK(b.imu.size() >= 200 && b.imu.size() <= 202);
    NEAR(b.imu[10].t, 0.52, 0.001);              // mean time and value of five samples
    NEAR(b.imu[10].accel.x, 2, 0.011); NEAR(b.imu[10].accel.z, -9.81, 0.011); NEAR(b.imu[10].gyro.z, 0.2, 0.0006);
    CHECK(b.gps.size() == 10);                   // the first one was before the start
    NEAR(b.gps[0].t, 0.7, 0.001); NEAR(b.gps[0].lat, kLat + 1e-3, 6e-8); NEAR(b.gps[1].lon, kLon, 6e-8);
    NEAR(b.gps[1].heading, 0.6, 0.0006); CHECK(!b.gps[0].has_heading && b.gps[1].has_heading && b.gps[1].has_speed);
    NEAR(b.gps[1].accuracy, 4, 0.051); NEAR(b.gps[1].speed_accuracy, 0.3, 0.0051);
    CHECK(b.pressure.size() >= 20);
    NEAR(b.pressure[4].hpa, 1000.22, 0.006);
}

void refusesNonsense(const Folder& f) {
    const std::string path = recorded(f, "first", 3);
    const std::string before = readAll(path);
    TripWriter w;
    CHECK(!w.open(path, "{}"));                  // never overwrites
    CHECK(readAll(path) == before);
    CHECK(!w.open(f.file("no/such/folder"), "{}"));
    CHECK(!w.close());
    CHECK(!w.open(f.file("huge_info"), std::string(300 * 1024, 'x')));
    w.state(simple(1));                          // without an open file nothing happens
    w.gps({});
    CHECK(w.open(f.file("second"), "{}"));
    CHECK(!w.open(f.file("third"), "{}"));       // one at a time
    LiveState s = simple(std::nan(""));
    w.state(s);
    CHECK(w.close() && !w.failed());
    CHECK(!TripReader().open(f.file("second"))); // a trip without a single state cannot be shown
    // The same writer again, with more road users than fit.
    CHECK(w.open(f.file("fourth"), "{}"));
    s = simple(1);
    for (uint32_t i = 1; i <= 200; ++i) { Track o; o.id = i; o.x = static_cast<float>(i); s.tracks.push_back(o); }
    w.state(s);
    CHECK(w.close());
    TripReader r;
    CHECK(r.open(f.file("fourth")) && r.stateAt(0, s) && s.tracks.size() == kMaxTracks);
}

/// Well-formed files with values that no enumeration has: damage alone hardly ever produces them.
void rejectsImpossibleValues(const Folder& f) {
    for (int k = 0; k < 6; ++k) {
        const std::string path = f.file("impossible" + std::to_string(k));
        TripWriter w;
        CHECK(w.open(path, "{}"));
        for (int i = 0; i < 40; ++i) {
            LiveState s = simple(1 + i * 0.1);
            s.tracks.resize(1);
            s.tracks[0].id = 1;
            if (i >= 25) {                       // in the second chunk
                if (k == 0) s.alert.kind = static_cast<AlertKind>(200);
                if (k == 1) s.alert.level = static_cast<AlertLevel>(9);
                if (k == 2) s.view.sight = static_cast<Sight>(77);
                if (k == 3) s.limit.source = static_cast<SignSource>(3);
                if (k == 4) s.tracks[0].cls = ObjClass::COUNT;
            }
            w.state(s);
        }
        CHECK(w.close());
        TripReader r;
        LiveState q;
        CHECK(r.open(path));
        CHECK(r.stateAt(0.5, q) && q.tracks.size() == 1);
        const bool shown = r.stateAt(3, q) && q.tracks.size() == 1;
        CHECK(shown == (k == 5));                // 5: nothing wrong, to see that the test itself works
        for (const TripReader::Moment& m : r.moments()) CHECK(m.kind < AlertKind::COUNT);
    }
}

void reportsFullStorage(const Folder& f) {
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    rlimit small = old;
    small.rlim_cur = 9000;
    setrlimit(RLIMIT_FSIZE, &small);
    const std::string path = f.file("full");
    TripWriter w;
    CHECK(w.open(path, "{}"));
    Drive(3).record(w, 60);
    const bool failed = w.failed(), closed = w.close();
    setrlimit(RLIMIT_FSIZE, &old);
    CHECK(failed && !closed);
    TripReader r;                                // what was written before is still a good trip
    LiveState q;
    CHECK(r.open(path) && r.duration() > 3 && r.stateAt(r.duration(), q) && q.tracks.size() == 3);
    CHECK(readAll(path).size() <= 9000);
    // Space again: the rest is recorded and can be read, the lost part shows nothing.
    const std::string later = f.file("full_for_a_while");
    TripWriter v;
    Drive drive(3);
    CHECK(v.open(later, "{}"));
    setrlimit(RLIMIT_FSIZE, &small);
    for (int i = 0; i < 300; ++i) v.state(drive.at(i * 0.1));
    CHECK(v.failed());
    setrlimit(RLIMIT_FSIZE, &old);
    for (int i = 300; i < 600; ++i) v.state(drive.at(i * 0.1));
    CHECK(!v.close());                           // something is missing
    CHECK(r.open(later));
    NEAR(r.duration(), 59.9, 0.01);
    CHECK(r.stateAt(5, q) && q.tracks.size() == 3);
    CHECK(r.stateAt(27, q) && q.tracks.empty() && q.view.sight == Sight::BLIND);
    CHECK(r.stateAt(50, q) && q.tracks.size() == 3);
}

bool contains(const std::string& all, const void* bytes, size_t n) {
    return all.find(std::string(static_cast<const char*>(bytes), n)) != std::string::npos;
}

void sharesWithoutPlaces(const Folder& f) {
    const std::string path = recorded(f, "private", 40, 3, 1), shared = f.file("shared"), full = f.file("full_copy");
    CHECK(TripReader::exportCopy(path, shared, false, 0, 1e9f));
    CHECK(TripReader::exportCopy(path, full, true, 0, 1e9f));

    // By decoding: all states and sensor chunks.
    TripReader r;
    CHECK(r.open(shared));
    NEAR(r.duration(), 39.9, 0.01);
    CHECK(r.info() == "{}");
    LiveState q;
    for (double t = 0; t < 39.9; t += 0.1) {
        CHECK(r.stateAt(t, q));
        CHECK(!q.ego.gps_ok && q.ego.lat == 0 && q.ego.lon == 0 && q.ego.heading == 0 && q.ego.altitude == 0 && std::isinf(q.ego.gps_accuracy));
        CHECK(q.tracks.size() == 3 && q.ego.speed > 15 && q.t < 40);
    }
    const TripBlock none = sensorsOf(shared);
    CHECK(none.gps.empty() && none.imu.empty() && none.pressure.empty());
    CHECK(sensorsOf(full).gps.size() == 40);

    // By searching: no text, no position, no time in any plain form.
    const std::string all = readAll(shared), old = readAll(path);
    CHECK(old.find("2027") != std::string::npos && old.find("M-AB") != std::string::npos);
    CHECK(all.find("2027") == std::string::npos && all.find("M-AB") == std::string::npos && all.find("start") == std::string::npos);
    for (int i = 0; i <= 40; ++i) {
        const GpsFix g = Drive::fix(i);
        const float  lat = static_cast<float>(g.lat), lon = static_cast<float>(g.lon);
        const double doubles[] = {g.lat, g.lon, g.t};
        const int32_t whole[] = {static_cast<int32_t>(std::llround(g.lat * 1e6)), static_cast<int32_t>(std::llround(g.lon * 1e6)),
                                 static_cast<int32_t>(std::llround(g.lat * 1e7)), static_cast<int32_t>(std::llround(g.lon * 1e7)),
                                 static_cast<int32_t>(std::llround(g.t * 1e3))};
        for (const double& d : doubles) CHECK(!contains(all, &d, sizeof d));
        CHECK(!contains(all, &lat, 4) && !contains(all, &lon, 4));
        for (const int32_t& v : whole) CHECK(!contains(all, &v, 4));
    }
    // Two trips that differ only in place and time give the same copy, byte for byte:
    // so nothing about place and time can be left in it.
    auto elsewhere = [&](const std::string& name, double lat, double clock) {
        TripWriter w;
        CHECK(w.open(f.file(name), "{\"start\":" + std::to_string(clock) + "}"));
        Drive d(3, 1, 42);
        for (int i = 0; i < 300; ++i) {
            LiveState s = d.at(i / 10.0);
            s.t += clock; s.ego.t += clock;
            s.ego.lat += lat; s.ego.lon -= lat; s.ego.heading += static_cast<float>(lat); s.ego.altitude += static_cast<float>(lat);
            w.state(s);
            GpsFix g = Drive::fix(i / 10.0);
            g.t += clock; g.lat += lat;
            w.gps(g);
            w.pressure(s.t, 950 + static_cast<float>(lat));
        }
        CHECK(w.close());
        CHECK(TripReader::exportCopy(f.file(name), f.file(name + "_shared"), false, 0, 1e9f));
        return readAll(f.file(name + "_shared"));
    };
    const std::string here = elsewhere("here", 0, 0), there = elsewhere("there", 3, 86400);
    CHECK(here.size() > 1000 && here == there);
    CHECK(readAll(f.file("here")) != readAll(f.file("there")));
}

void copiesParts(const Folder& f) {
    const std::string path = recorded(f, "source", 40, 3, 1), full = f.file("same"), part = f.file("part");
    TripReader a, b;
    LiveState p, q;
    // Complete copy: identical values, also after copying the copy.
    CHECK(TripReader::exportCopy(path, full, true, 0, 1e9f));
    CHECK(TripReader::exportCopy(full, full, true, 0, 1e9f));          // onto itself
    CHECK(a.open(path) && b.open(full) && a.info() == b.info() && a.duration() == b.duration());
    for (double t = 0; t < 40; t += 0.37) {
        CHECK(a.stateAt(t, p) && b.stateAt(t, q));
        CHECK(p.ego.lat == q.ego.lat && p.ego.speed == q.ego.speed && p.lanes.left.c2 == q.lanes.left.c2 && p.tracks.size() == q.tracks.size());
        for (size_t i = 0; i < p.tracks.size(); ++i) CHECK(p.tracks[i].x == q.tracks[i].x && p.tracks[i].ttc == q.tracks[i].ttc);
    }
    // A part starts at 0 again and holds nothing from outside.
    CHECK(TripReader::exportCopy(path, part, true, 10.03f, 20));
    CHECK(b.open(part));
    NEAR(b.duration(), 9.9, 0.02);
    CHECK(a.stateAt(15.1, p) && b.stateAt(5, q));
    NEAR(p.ego.speed, q.ego.speed, 1e-4);
    NEAR(p.ego.lat, q.ego.lat, 1e-9);
    const TripBlock s = sensorsOf(part);
    CHECK(s.gps.size() == 10 && s.gps.front().t >= 0 && s.gps.back().t <= 10);
    // An alert that began before the part keeps its age.
    const std::string alert = f.file("alert");
    TripWriter w;
    CHECK(w.open(alert, "{}"));
    for (int i = 0; i < 200; ++i) {
        LiveState l = simple(100 + i * 0.1);
        if (i >= 80 && i < 150) l.alert = {AlertKind::CLOSING_IN, AlertLevel::CRITICAL, 1, 108.0, 0};
        w.state(l);
    }
    CHECK(w.close() && TripReader::exportCopy(alert, part, true, 10, 19));
    CHECK(a.open(alert) && a.stateAt(12, p) && b.open(part) && b.stateAt(2, q));
    CHECK(q.alert.kind == AlertKind::CLOSING_IN && q.alert.level == AlertLevel::CRITICAL);
    NEAR(p.t - p.alert.since, 4, 0.01);
    NEAR(q.t - q.alert.since, 4, 0.01);
    // Nonsense leaves neither a result nor remains.
    CHECK(!TripReader::exportCopy(path, f.file("x"), true, 20, 10));
    CHECK(!TripReader::exportCopy(path, f.file("x"), true, std::nanf(""), 10));
    CHECK(!TripReader::exportCopy(f.file("missing"), f.file("x"), true, 0, 10));
    CHECK(!TripReader::exportCopy(path, f.file("no/folder"), true, 0, 10));
    CHECK(!std::filesystem::exists(f.file("x")) && !std::filesystem::exists(f.file("x.part")));
}

void readsFromSeveralThreads(const Folder& f) {
    const std::string path = recorded(f, "threads", 30);
    TripReader r;
    CHECK(r.open(path));
    int wrong[3] = {};
    std::vector<std::thread> threads;
    for (int k = 0; k < 3; ++k)
        threads.emplace_back([&, k] {
            LiveState q;
            Drive truth(3, 0);
            for (int i = 0; i < 2000; ++i) {
                const double t = std::fmod(i * (0.1 + 7.3 * k), 29);
                if (!r.stateAt(t, q) || std::fabs(q.ego.speed - truth.at(t).ego.speed) > 0.02f) ++wrong[k];
            }
        });
    for (std::thread& t : threads) t.join();
    CHECK(wrong[0] + wrong[1] + wrong[2] == 0);
}

} // namespace

int main() {
    const char* check = "123456789";
    CHECK(crc32(reinterpret_cast<const uint8_t*>(check), 9) == 0xCBF43926u);     // published test value
    const Folder folder;
    keepsEveryMember(folder);
    unknownStaysUnknown(folder);
    staysSmallAndQuick(folder);
    survivesCrash(folder);
    stopsAtDamage(folder);
    playsAtAnyRate(folder);
    turnsTheShortWay(folder);
    roadUsersComeAndGo(folder);
    linesDoNotSweep(folder);
    showsNothingInPauses(folder);
    marksMoments(folder);
    storesSensors(folder);
    refusesNonsense(folder);
    rejectsImpossibleValues(folder);
    reportsFullStorage(folder);
    sharesWithoutPlaces(folder);
    copiesParts(folder);
    readsFromSeveralThreads(folder);
    return REPORT();
}
