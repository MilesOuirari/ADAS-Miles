/**
 * Replays a recorded drive through the complete engine, in the order the data
 * arrived, and writes what the driver would have seen at every camera picture.
 *
 *   ffmpeg -i <drive>/video.hevc -f rawvideo -pix_fmt yuv420p - |
 *     drive_test --drive <folder> --detector <tflite> [--signs <tflite>] [--facing <tflite>] [--scene <tflite>] --out <csv>
 *                [--size 1164x874] [--focal 910] [--every 2] [--threads 2] [--tier 1]
 *                [--trip <file>] [--car width,lens_to_bumper,lens_offset] [--record <file>]
 *
 * --facing and --scene add the closer look at road users and the street around; they come into the trip file.
 * --every N analyses every Nth picture (2 = 10 per second for a 20 Hz video).
 * --record keeps what the detector saw, so that replay can repeat tracking and warnings without the pictures.
 * --eye <road.tflite> takes the own movement from the camera alone, as the switch "Camera only" does.
 * --pose pitch,yaw,roll,height starts with a position of an earlier drive.
 * --offroad <way file> switches the off-road mode on, with --ground <tflite> also its network; imu.csv then counts as what the sensors deliver.
 * --street N is the tier of the scene network (0 = almost rests, as the app does in the off-road mode).
 * --slower N imitates a phone that needs N times the computing time: pictures that come during the analysis are lost.
 */
#include "miles/engine.hpp"
#include "miles/log.hpp"
#include "miles/offroad.hpp"
#include "recording.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>

using namespace miles;

namespace {

std::vector<std::vector<double>> table(const std::string& path) {
    std::vector<std::vector<double>> rows;
    std::ifstream f(path);
    std::string line, cell;
    std::getline(f, line);
    while (std::getline(f, line)) {
        std::vector<double> r;
        std::stringstream s(line);
        while (std::getline(s, cell, ',')) r.push_back(std::strtod(cell.c_str(), nullptr));
        if (!r.empty()) rows.push_back(r);
    }
    return rows;
}

/// Of this thread alone, so that other programs on the computer do not count [ms].
double worked() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return 1e3 * static_cast<double>(t.tv_sec) + 1e-6 * static_cast<double>(t.tv_nsec);
}

} // namespace

int main(int argc, char** argv) {
    std::map<std::string, std::string> o{{"--size", "1164x874"}, {"--focal", "910"}, {"--every", "2"}, {"--slower", "0"},
                                         {"--threads", "2"}, {"--tier", "1"}, {"--street", "2"}, {"--car", "1.85,1.7,0"}};
    for (int i = 1; i + 1 < argc; i += 2) o[argv[i]] = argv[i + 1];
    if (!o.count("--drive") || !o.count("--detector") || !o.count("--out")) {
        std::fprintf(stderr, "usage: see drive_test.cpp\n");
        return 2;
    }
    int w = 0, h = 0;
    if (std::sscanf(o["--size"].c_str(), "%dx%d", &w, &h) != 2 || w < 16 || h < 16) return 2;
    const float focal = std::strtof(o["--focal"].c_str(), nullptr);
    const int every = std::max(1, std::atoi(o["--every"].c_str()));

    EngineConfig config;
    config.detector_model = o["--detector"];
    config.sign_model = o["--signs"];
    config.facing_model = o["--facing"];
    config.scene_model = o["--scene"];
    config.step_by_step = true;
    config.threads = std::atoi(o["--threads"].c_str());
    std::sscanf(o["--car"].c_str(), "%f,%f,%f", &config.car.width, &config.car.lens_to_bumper, &config.car.lens_offset);
    config.warnings.lane_drift = true;
    Engine engine;
    if (!engine.start(config)) { std::fprintf(stderr, "engine did not start\n"); return 1; }
    engine.setTier(std::atoi(o["--tier"].c_str()), std::atoi(o["--street"].c_str()));
    const bool rough = o.count("--offroad") > 0;
    if (rough) {
        OffRoadConfig c;
        c.way_file = o["--offroad"];
        c.ground_model = o["--ground"];
        if (!engine.setOffRoad(&c)) return 1;
    }

    if (o.count("--eye") && !engine.setCameraOnly(o["--eye"])) return 1;
    if (o.count("--pose")) {
        CameraPose p;
        if (std::sscanf(o["--pose"].c_str(), "%f,%f,%f,%f", &p.pitch, &p.yaw, &p.roll, &p.height) != 4) return 2;
        p.valid = true;
        engine.restorePose(p);
    }

    const auto frames = table(o["--drive"] + "/frames.csv"), imu = table(o["--drive"] + "/imu.csv"),
               gps = table(o["--drive"] + "/gps.csv"), baro = table(o["--drive"] + "/pressure.csv");
    if (o.count("--trip") && !engine.startTrip(o["--trip"], "{}")) return 1;

    std::FILE* record = o.count("--record") ? std::fopen(o["--record"].c_str(), "w") : nullptr;
    if (record) engine.watch([record](const TrackerInput& i) { recording::write(record, i); });
    else if (o.count("--record")) return 1;

    std::FILE* out = std::fopen(o["--out"].c_str(), "w");
    if (!out) return 1;
    std::fprintf(out, "t,speed,speed_sigma,accel,yaw_rate,slope,slope_valid,pitch,yaw,roll,height,progress,valid,pitch_offset,"
                      "lanes,l0,l1,l2,l3,lconf,r0,r1,r2,r3,rconf,curvature,lead,lead_x,lead_v,lead_ttc,lead_sigma,lead_reliable,"
                      "headway,limit,sight,sight_reason,alert,level,serial,ms,tracks\n");

    std::vector<uint8_t> buffer(static_cast<size_t>(w) * h * 3 / 2);
    const double slower = std::strtod(o["--slower"].c_str(), nullptr);
    Time busy_until = -1e18;
    size_t i_imu = 0, i_gps = 0, i_baro = 0, n = 0;
    std::vector<double> times, own;
    auto f = [](const std::vector<double>& r, size_t i) { return static_cast<float>(r[i]); };
    for (; n < frames.size() && std::fread(buffer.data(), 1, buffer.size(), stdin) == buffer.size(); ++n) {
        const Time t = frames[n][0];
        for (; i_imu < imu.size() && imu[i_imu][0] <= t; ++i_imu) {
            const auto& r = imu[i_imu];
            engine.imu(r[0], {f(r, 1), f(r, 2), f(r, 3)}, {f(r, 4), f(r, 5), f(r, 6)});
            if (rough) { engine.accel(r[0], {f(r, 1), f(r, 2), f(r, 3)}); engine.gyro(r[0], {f(r, 4), f(r, 5), f(r, 6)}); }
        }
        for (; i_gps < gps.size() && gps[i_gps][0] <= t; ++i_gps) {
            const auto& r = gps[i_gps];
            if (r.size() < 8) continue;
            GpsFix g;
            g.t = r[0]; g.lat = r[1]; g.lon = r[2];
            g.speed = f(r, 3); g.altitude = f(r, 4); g.heading = f(r, 5);
            g.accuracy = f(r, 6); g.speed_accuracy = f(r, 7);
            g.has_speed = g.has_altitude = true;
            g.has_heading = g.speed > 2;
            engine.gps(g);
        }
        for (; i_baro < baro.size() && baro[i_baro][0] <= t; ++i_baro) engine.pressure(baro[i_baro][0], f(baro[i_baro], 1));

        double ms = 0;
        if (n % static_cast<size_t>(every) == 0 && t >= busy_until) {
            Picture p;
            p.t = t;
            p.cam = {w, h, focal, focal, w / 2.0f - 0.5f, h / 2.0f - 0.5f};
            p.width = w; p.height = h;
            p.y = buffer.data();
            p.u = p.y + w * h;
            p.v = p.u + (w / 2) * (h / 2);
            p.y_stride = w; p.uv_stride = w / 2; p.uv_step = 1;
            const auto a = std::chrono::steady_clock::now();
            const std::clock_t work = std::clock();
            const double before = worked();
            engine.picture(p);
            own.push_back(worked() - before);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
            times.push_back(ms);
            busy_until = t + slower * static_cast<double>(std::clock() - work) / CLOCKS_PER_SEC;
        }
        LiveState s;
        if (!engine.stateAt(t, s)) continue;
        if (record) recording::write(record, t, s.ego);
        const Track* lead = s.lead();
        std::fprintf(out, "%.4f,%.3f,%.3f,%.3f,%.4f,%.4f,%d,%.5f,%.5f,%.5f,%.3f,%.2f,%d,%.5f,"
                          "%d,%.3f,%.5f,%.7f,%.9f,%.2f,%.3f,%.5f,%.7f,%.9f,%.2f,%.6f,%u,%.2f,%.2f,%.2f,%.2f,%d,"
                          "%.2f,%d,%d,%d,%d,%d,%u,%.1f,",
                     t, s.ego.speed, s.ego.speed_sigma, s.ego.accel, s.ego.yaw_rate, s.ego.slope, s.ego.slope_valid,
                     s.pose.pitch, s.pose.yaw, s.pose.roll, s.pose.height, s.pose.progress, s.pose.valid, s.ego.pitch_offset,
                     s.lanes.valid, s.lanes.left.c0, s.lanes.left.c1, s.lanes.left.c2, s.lanes.left.c3, s.lanes.left.confidence,
                     s.lanes.right.c0, s.lanes.right.c1, s.lanes.right.c2, s.lanes.right.c3, s.lanes.right.confidence,
                     s.lanes.curvature, lead ? lead->id : 0, lead ? lead->x : -1, lead ? lead->vx : 0, lead ? lead->ttc : -1,
                     lead ? lead->sigma_x : -1, lead ? lead->reliable : 0, s.headway, s.limit.kmh,
                     static_cast<int>(s.view.sight), static_cast<int>(s.view.reason), static_cast<int>(s.alert.kind),
                     static_cast<int>(s.alert.level), s.alert.serial, ms);
        // id:class:x:y:vx:reliable:in_path;...
        for (const Track& k : s.tracks)
            std::fprintf(out, "%u:%d:%.1f:%.1f:%.1f:%d:%d;", k.id, static_cast<int>(k.cls), k.x, k.y, k.vx, k.reliable, k.in_path);
        std::fputc('\n', out);
    }
    std::fclose(out);
    if (record && std::fclose(record) != 0) return 1;
    if (o.count("--trip") && !engine.stopTrip()) return 1;
    if (!times.empty()) {
        std::sort(times.begin(), times.end());
        std::sort(own.begin(), own.end());
        std::printf("%zu pictures, %zu analysed, median %.1f ms, 95%% %.1f ms, work of the vision thread %.2f ms\n", n, times.size(), times[times.size() / 2],
                    times[times.size() * 95 / 100], own[own.size() / 2]);
    }
    return n > 0 ? 0 : 1;
}
