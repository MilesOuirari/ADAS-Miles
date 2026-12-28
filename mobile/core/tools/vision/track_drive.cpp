/**
 * Runs only the detector and the tracker over a recorded drive. Speed and camera
 * angles come from the truth files, so that errors of the other parts do not mix
 * in. Writes the same table as drive_test; evaluate.py compares it with the radar.
 *
 *   ffmpeg -i <drive>/video.hevc -f rawvideo -pix_fmt yuv420p - |
 *     track_drive --drive <folder> --detector <tflite> --out <csv>
 *                 [--facing <tflite>] [--size 1164x874] [--focal 910] [--every 2] [--threads 2] [--height 1.2]
 *                 [--pitch-error 0] [--yaw-error 0] [--crop 1] [--car width,lens_to_bumper,lens_offset]
 *
 * --pitch-error and --yaw-error (degrees) show what a bad calibration does.
 */
#include "miles/detector.hpp"
#include "miles/picture.hpp"
#include "miles/tracker.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

using namespace miles;

namespace {

using Table = std::vector<std::vector<double>>;

Table table(const std::string& path) {
    Table rows;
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

/// Mean of a column between two times, or the last value before if there is none.
double mean(const Table& rows, size_t column, double from, double to) {
    auto before = [](const std::vector<double>& r, double t) { return r[0] < t; };
    auto it = std::lower_bound(rows.begin(), rows.end(), from, before);
    double sum = 0;
    int n = 0;
    for (; it != rows.end() && (*it)[0] <= to; ++it, ++n) sum += (*it)[column];
    if (n > 0) return sum / n;
    return it != rows.begin() ? (*(it - 1))[column] : 0;
}

double median(const Table& rows, size_t column) {
    std::vector<double> v;
    for (const auto& r : rows) if (std::isfinite(r[column])) v.push_back(r[column]);
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(v.size() / 2), v.end());
    return v[v.size() / 2];
}

} // namespace

int main(int argc, char** argv) {
    std::map<std::string, std::string> o{{"--size", "1164x874"}, {"--focal", "910"}, {"--every", "2"}, {"--threads", "2"},
                                         {"--height", "1.2"}, {"--pitch-error", "0"}, {"--yaw-error", "0"}, {"--crop", "1"},
                                         {"--car", "1.85,1.7,0"}};
    for (int i = 1; i + 1 < argc; i += 2) o[argv[i]] = argv[i + 1];
    int w = 0, h = 0;
    if (!o.count("--drive") || !o.count("--detector") || !o.count("--out") ||
        std::sscanf(o["--size"].c_str(), "%dx%d", &w, &h) != 2 || w < 16 || h < 16) {
        std::fprintf(stderr, "usage: see track_drive.cpp\n");
        return 2;
    }
    auto number = [&](const char* name) { return std::strtof(o[name].c_str(), nullptr); };
    const float focal = number("--focal"), degree = 3.14159265f / 180;
    const size_t every = static_cast<size_t>(std::max(1.0f, number("--every")));

    const Table frames = table(o["--drive"] + "/frames.csv"), imu = table(o["--drive"] + "/imu.csv"),
                speed = table(o["--drive"] + "/truth_speed.csv"), pose_table = table(o["--drive"] + "/truth_pose.csv");
    if (frames.empty() || imu.empty() || speed.empty() || pose_table.empty()) return 1;
    CameraPose pose;
    pose.pitch = static_cast<float>(median(pose_table, 1)) + number("--pitch-error") * degree;
    pose.yaw = static_cast<float>(median(pose_table, 2)) + number("--yaw-error") * degree;
    pose.height = number("--height");
    pose.progress = 1;
    pose.valid = true;

    Detector detector;
    if (!detector.load(o["--detector"], static_cast<int>(number("--threads")))) return 1;
    if (o.count("--facing") && !detector.loadFacing(o["--facing"], static_cast<int>(number("--threads")), 8)) return 1;
    VehicleShape car;
    std::sscanf(o["--car"].c_str(), "%f,%f,%f", &car.width, &car.lens_to_bumper, &car.lens_offset);
    Tracker tracker(car);

    std::FILE* out = std::fopen(o["--out"].c_str(), "w");
    if (!out) return 1;
    std::fprintf(out, "t,speed,speed_sigma,accel,yaw_rate,slope,slope_valid,pitch,yaw,roll,height,progress,valid,pitch_offset,"
                      "lanes,l0,l1,l2,l3,lconf,r0,r1,r2,r3,rconf,curvature,lead,lead_x,lead_v,lead_ttc,lead_sigma,lead_reliable,"
                      "headway,limit,sight,sight_reason,alert,level,serial,ms,tracks\n");
    std::vector<uint8_t> buffer(static_cast<size_t>(w) * static_cast<size_t>(h) * 3 / 2);
    std::vector<double> times;
    Image image;
    double curvature = 0;
    for (size_t n = 0; n < frames.size() && std::fread(buffer.data(), 1, buffer.size(), stdin) == buffer.size(); ++n) {
        if (n % every) continue;
        const double t = frames[n][0];
        Picture p;
        p.t = t;
        p.cam = {w, h, focal, focal, static_cast<float>(w) / 2 - 0.5f, static_cast<float>(h) / 2 - 0.5f};
        p.width = w; p.height = h;
        p.y = buffer.data(); p.u = p.y + w * h; p.v = p.u + (w / 2) * (h / 2);
        p.y_stride = w; p.uv_stride = w / 2;
        EgoMotion ego;
        ego.t = t;
        ego.speed = static_cast<float>(mean(speed, 1, t - 0.05, t));
        ego.speed_sigma = 0.3f;
        ego.accel = static_cast<float>((ego.speed - mean(speed, 1, t - 0.45, t - 0.4)) / 0.4);
        ego.yaw_rate = static_cast<float>(mean(imu, 6, t - 0.2, t));
        if (ego.speed > 3) curvature += 0.3 * (std::clamp<double>(ego.yaw_rate / ego.speed, -0.1, 0.1) - curvature);

        const auto begin = std::chrono::steady_clock::now();
        if (!convert(p, 1280, image)) return 1;
        const Box crop = number("--crop") > 0 ? Detector::roadCrop(image.cam, pose, static_cast<float>(curvature)) : Box{};
        tracker.update(t, image.cam, pose, ego, LaneState{}, detector.run(image, crop));
        const std::vector<Track> tracks = tracker.tracks(t);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        times.push_back(ms);

        Track none;
        none.x = none.vx = none.ttc = none.sigma_x = NAN;
        const Track* lead = &none;
        for (const Track& k : tracks) if (k.id == tracker.leadId() && k.id) lead = &k;
        std::fprintf(out, "%.4f,%.3f,%.3f,%.3f,%.5f,0,0,%.5f,%.5f,0,%.3f,1,1,0,0,0,0,0,0,0,0,0,0,0,0,%.6f,%u,%.3f,%.3f,%.3f,%.3f,%d,"
                          "%.3f,0,0,0,0,0,0,%.1f,",
                     t, static_cast<double>(ego.speed), 0.3, static_cast<double>(ego.accel), static_cast<double>(ego.yaw_rate),
                     static_cast<double>(pose.pitch), static_cast<double>(pose.yaw), static_cast<double>(pose.height), curvature,
                     lead->id, static_cast<double>(lead->x), static_cast<double>(lead->vx), static_cast<double>(lead->ttc),
                     static_cast<double>(lead->sigma_x), lead->reliable, static_cast<double>(lead->x / std::max(1.0f, ego.speed)), ms);
        for (const Track& k : tracks)
            std::fprintf(out, "%u:%d:%.2f:%.2f:%.2f:%d:%d;", k.id, static_cast<int>(k.cls), static_cast<double>(k.x),
                         static_cast<double>(k.y), static_cast<double>(k.vx), k.reliable, k.in_path);
        std::fputc('\n', out);
    }
    std::fclose(out);
    if (times.empty()) return 1;
    std::sort(times.begin(), times.end());
    std::printf("%zu pictures, median %.0f ms, 95%% %.0f ms\n", times.size(), times[times.size() / 2], times[times.size() * 95 / 100]);
    return 0;
}
