/**
 * Runs the sign reader over a sequence of pictures and writes what it saw and decided.
 *
 *   ffmpeg -i <video> -f rawvideo -pix_fmt rgb24 - |
 *     sign_test --model signs.tflite --motion motion.csv --out result.csv --size 1280x720 --focal 930
 *               [--pose pitch,yaw,roll,height] [--threads 1]
 *
 * motion.csv: a header line, then t,speed,yaw_rate for every picture (seconds, m/s, rad/s).
 * Without --pose the mount counts as unknown. The last column of the result lists the signs
 * of the picture as kmh:score:x0:y0:x1:y1:wet:town, separated by semicolons.
 */
#include "miles/signs.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>

using namespace miles;

int main(int argc, char** argv) {
    std::map<std::string, std::string> o{{"--size", "1280x720"}, {"--focal", "930"}, {"--threads", "1"}};
    for (int i = 1; i + 1 < argc; i += 2) o[argv[i]] = argv[i + 1];
    int w = 0, h = 0;
    if (!o.count("--model") || !o.count("--motion") || !o.count("--out") ||
        std::sscanf(o["--size"].c_str(), "%dx%d", &w, &h) != 2 || w < 64 || h < 64) {
        std::fprintf(stderr, "usage: see sign_test.cpp\n");
        return 2;
    }
    SignReader reader;
    if (!reader.load(o["--model"], std::atoi(o["--threads"].c_str()))) return 1;

    const float focal = std::strtof(o["--focal"].c_str(), nullptr);
    Image image;
    image.cam = {w, h, focal, focal, 0.5f * static_cast<float>(w - 1), 0.5f * static_cast<float>(h - 1)};
    image.rgb.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    CameraPose pose;
    if (o.count("--pose")) {
        std::sscanf(o["--pose"].c_str(), "%f,%f,%f,%f", &pose.pitch, &pose.yaw, &pose.roll, &pose.height);
        pose.progress = 1;
        pose.valid = true;
    }
    std::ifstream motion(o["--motion"]);
    std::string   line;
    std::getline(motion, line);
    std::FILE* out = std::fopen(o["--out"].c_str(), "w");
    if (!motion || !out) {
        std::fprintf(stderr, "cannot read %s or write %s\n", o["--motion"].c_str(), o["--out"].c_str());
        return 1;
    }
    std::fprintf(out, "t,kmh,confidence,distance,wet,signs\n");
    std::vector<double> ms;
    while (std::getline(motion, line) && std::fread(image.rgb.data(), 1, image.rgb.size(), stdin) == image.rgb.size()) {
        EgoMotion ego;
        if (std::sscanf(line.c_str(), "%lf,%f,%f", &ego.t, &ego.speed, &ego.yaw_rate) != 3) break;
        ego.speed_sigma = 0.3f;
        image.t = ego.t;
        const auto a = std::chrono::steady_clock::now();
        const SpeedLimit limit = reader.update(image, ego, pose);
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
        std::fprintf(out, "%.3f,%d,%.2f,%.1f,%d,", ego.t, limit.kmh, limit.confidence, limit.distance, limit.wet_only);
        for (const SignSighting& s : reader.sightings())
            std::fprintf(out, "%d:%.2f:%.0f:%.0f:%.0f:%.0f:%d:%d;", s.kmh, s.score, s.box.x0, s.box.y0, s.box.x1, s.box.y1, s.wet_plate, s.town);
        std::fprintf(out, "\n");
    }
    std::fclose(out);
    if (!ms.empty()) {
        std::sort(ms.begin(), ms.end());
        std::printf("%zu pictures, %.2f ms each (median), %.2f ms (fastest tenth)\n", ms.size(), ms[ms.size() / 2], ms[ms.size() / 10]);
    }
    return 0;
}
