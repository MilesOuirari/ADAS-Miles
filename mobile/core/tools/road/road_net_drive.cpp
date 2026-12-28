/**
 * Runs the road network over a video and writes what it sees, one line of JSON per pair of pictures.
 *
 *   ffmpeg -i video -f rawvideo -pix_fmt yuv420p - |
 *     road_net_drive --net road.tflite --poses poses.csv --out looks.jsonl [--size 1164x874] [--focal 910] [--every 4]
 *
 * poses.csv: header, then one line per picture of the video with t,pitch,yaw,roll,height,valid.
 */
#include "miles/road_net.hpp"
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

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
        if (r.size() == 6) rows.push_back(r);
    }
    return rows;
}

void write(std::FILE* f, const char* name, const RoadEdge& e) {
    std::fprintf(f, ",\"%s\":[", name);
    for (size_t i = 0; i < e.points.size(); ++i)
        std::fprintf(f, "%s[%.1f,%.3f,%.3f]", i ? "," : "", e.points[i].x, e.points[i].y, e.points[i].sigma);
    std::fputs("]", f);
}

void write(std::FILE* f, const LaneLine& l, float sigma) {
    std::fprintf(f, "[%.4f,%.6g,%.6g,%.6g,%.1f,%.3f,%.3f]", l.c0, l.c1, l.c2, l.c3, l.x_end, l.confidence, l.confidence > 0 ? sigma : -1);
}

} // namespace

int main(int argc, char** argv) {
    std::map<std::string, std::string> o{{"--size", "1164x874"}, {"--focal", "910"}, {"--every", "4"}};
    for (int i = 1; i + 1 < argc; i += 2) o[argv[i]] = argv[i + 1];
    int w = 0, h = 0;
    if (!o.count("--net") || !o.count("--poses") || !o.count("--out") || std::sscanf(o["--size"].c_str(), "%dx%d", &w, &h) != 2 || w < 16 || h < 16) {
        std::fprintf(stderr, "usage: see road_net_drive.cpp\n");
        return 2;
    }
    const float focal = std::strtof(o["--focal"].c_str(), nullptr);
    const size_t every = static_cast<size_t>(std::max(1, std::atoi(o["--every"].c_str())));
    const auto poses = table(o["--poses"]);
    RoadNet net;
    if (!net.load(o["--net"], 1)) return 1;
    std::FILE* out = std::fopen(o["--out"].c_str(), "w");
    if (!out) return 1;

    std::vector<uint8_t> buffer(static_cast<size_t>(w) * static_cast<size_t>(h) * 3 / 2);
    const std::clock_t begin = std::clock();
    size_t looks = 0;
    for (size_t n = 0; n < poses.size() && std::fread(buffer.data(), 1, buffer.size(), stdin) == buffer.size(); ++n) {
        if (n % every) continue;
        const auto f = [&](size_t i) { return static_cast<float>(poses[n][i]); };
        Picture p;
        p.t = poses[n][0];
        p.cam = {w, h, focal, focal, static_cast<float>(w) / 2 - 0.5f, static_cast<float>(h) / 2 - 0.5f};
        p.width = w; p.height = h;
        p.y = buffer.data();
        p.u = p.y + static_cast<ptrdiff_t>(w) * h;
        p.v = p.u + static_cast<ptrdiff_t>(w / 2) * (h / 2);
        p.y_stride = w; p.uv_stride = w / 2; p.uv_step = 1;
        CameraPose pose;
        pose.pitch = f(1); pose.yaw = f(2); pose.roll = f(3); pose.height = f(4); pose.valid = f(5) > 0;
        RoadLook l;
        if (!net.run(p, pose, l)) continue;
        ++looks;
        std::fprintf(out, "{\"t\":%.4f,\"height\":%.3f,\"lead\":[%.3f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f],\"motion\":[%.2f,%.2f,%.4f,%.5f,%.5f],\"lines\":[",
                     l.t, l.height, l.lead.probability, l.lead.x, l.lead.y, l.lead.vx, l.lead.accel, l.lead.sigma_x, l.lead.sigma_vx,
                     l.motion.speed, l.motion.speed_sigma, l.motion.yaw_rate, l.motion.yaw, l.motion.pitch);
        const LaneLine* lines[4] = {&l.lanes.left2, &l.lanes.left, &l.lanes.right, &l.lanes.right2};
        for (size_t i = 0; i < 4; ++i) { if (i) std::fputc(',', out); write(out, *lines[i], l.lane_sigma[i]); }
        std::fprintf(out, "],\"valid\":%d,\"width\":%.2f,\"curvature\":%.6f", l.lanes.valid, l.lanes.width, l.lanes.curvature);
        write(out, "left", l.left);
        write(out, "right", l.right);
        std::fputs("}\n", out);
    }
    if (std::fclose(out) != 0) return 1;
    std::printf("%zu looks, %.0f ms of computing each\n", looks, looks ? 1e3 * static_cast<double>(std::clock() - begin) / CLOCKS_PER_SEC / static_cast<double>(looks) : 0.0);
    return looks ? 0 : 1;
}
