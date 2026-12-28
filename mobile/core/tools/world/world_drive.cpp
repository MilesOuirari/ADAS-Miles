/**
 * Runs the map of the surroundings over a recording of label fields and writes what it knows after every look.
 *
 *   world_drive recording.looks result.jsonl [ground.bin]
 *
 * A recording can be made from any pictures with labelled surfaces and a known own movement.
 * Recording: "MLOOK1\n", then entries that begin with one letter. All numbers are little-endian.
 *   C  int32 width, height; float fx, fy, cx, cy              camera of the upright picture
 *   P  float pitch, yaw, roll, height                         how it is mounted
 *   R                                                         start anew
 *   M  double t; float speed, yaw_rate, pitch_offset          own movement
 *   T  int32 n; n x (int32 class; float x, y, vx, vy, length, width)     road users
 *   L  double t; int32 columns, rows; float area[4]; surface; score; int32 n; n x (float box[4], score;
 *      int32 colour; float colour_score; int32 arrow)         a look, with the last movement and road users
 *   D  int32 n; n x uint16                                    before a look: distances of its cells [cm], 0 = not known
 */
#include "miles/surroundings.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <vector>

using namespace miles;

namespace {

struct Reader {
    std::FILE* f;
    bool ok = true;
    template <class T> T get() { T v{}; ok = ok && std::fread(&v, sizeof v, 1, f) == 1; return v; }
    void bytes(std::vector<uint8_t>& out, size_t n) { out.resize(n); ok = ok && std::fread(out.data(), 1, n, f) == n; }
};

/// Computing time of this thread [ms]: other programs on the machine do not count.
double cpu() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return 1e3 * static_cast<double>(t.tv_sec) + 1e-6 * static_cast<double>(t.tv_nsec);
}

void writeEdge(std::FILE* out, const char* name, const RoadEdge& e) {
    std::fprintf(out, ",\"%s\":{\"kind\":%d,\"conf\":%.2f,\"points\":[", name, static_cast<int>(e.kind), e.confidence);
    for (size_t i = 0; i < e.points.size(); ++i)
        std::fprintf(out, "%s[%.2f,%.2f,%.2f,%d]", i ? "," : "", e.points[i].x, e.points[i].y, e.points[i].sigma, i < e.open.size() ? e.open[i] : 0);
    std::fprintf(out, "]}");
}

void write(std::FILE* out, const Surroundings& s, long look, double ms) {
    std::fprintf(out, "{\"look\":%ld,\"t\":%.3f,\"ms\":%.3f", look, s.t, ms);
    writeEdge(out, "left", s.left);
    writeEdge(out, "right", s.right);
    std::fprintf(out, ",\"arms\":[");
    for (size_t i = 0; i < s.arms.size(); ++i) {
        const RoadArm& a = s.arms[i];
        std::fprintf(out, "%s[%.2f,%.2f,%.3f,%.2f,%.2f]", i ? "," : "", a.x, a.y, a.heading, a.width, a.confidence);
    }
    std::fprintf(out, "],\"things\":[");
    for (size_t i = 0; i < s.things.size(); ++i) {
        const Thing& o = s.things[i];
        std::fprintf(out, "%s[%u,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.3f,%.2f,%d,%d,%d]", i ? "," : "", o.id, static_cast<int>(o.kind), o.x, o.y,
                     o.bottom, o.width, o.depth, o.height, o.heading, o.confidence, static_cast<int>(o.colour), o.arrow, o.ours);
    }
    std::fprintf(out, "]}\n");
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "world_drive recording.looks result.jsonl [ground.bin]\n"); return 2; }
    std::FILE* in = std::fopen(argv[1], "rb");
    std::FILE* out = std::fopen(argv[2], "w");
    std::FILE* ground = argc > 3 ? std::fopen(argv[3], "wb") : nullptr;
    char magic[7];
    if (!in || !out || std::fread(magic, 1, 7, in) != 7 || std::memcmp(magic, "MLOOK1\n", 7) != 0) { std::fprintf(stderr, "can not read %s\n", argv[1]); return 1; }
    Reader r{in};
    SurroundingsMap map;
    Intrinsics cam;
    CameraPose pose;
    EgoMotion  ego;
    std::vector<Track> tracks;
    std::vector<float> range;
    std::vector<double> times;
    long looks = 0;
    for (int c; (c = std::fgetc(in)) != EOF && r.ok;) {
        if (c == 'C') {
            cam.width = r.get<int32_t>(); cam.height = r.get<int32_t>();
            cam.fx = r.get<float>(); cam.fy = r.get<float>(); cam.cx = r.get<float>(); cam.cy = r.get<float>();
        } else if (c == 'P') {
            pose.pitch = r.get<float>(); pose.yaw = r.get<float>(); pose.roll = r.get<float>(); pose.height = r.get<float>();
            pose.valid = true;
        } else if (c == 'R') {
            map.reset();
            tracks.clear();
        } else if (c == 'M') {
            ego.t = r.get<double>();
            ego.speed = r.get<float>(); ego.yaw_rate = r.get<float>(); ego.pitch_offset = r.get<float>();
            ego.speed_sigma = 0.3f;
            map.update(ego.t, cam, pose, ego, {}, tracks, {});
        } else if (c == 'T') {
            tracks.assign(static_cast<size_t>(std::clamp(r.get<int32_t>(), 0, 1000)), Track());
            for (Track& o : tracks) {
                o.cls = static_cast<ObjClass>(r.get<int32_t>());
                o.x = r.get<float>(); o.y = r.get<float>(); o.vx = r.get<float>(); o.vy = r.get<float>();
                o.length = r.get<float>(); o.width = r.get<float>();
            }
        } else if (c == 'D') {
            range.assign(static_cast<size_t>(std::clamp(r.get<int32_t>(), 0, 4096 * 4096)), 0);
            for (float& d : range) d = static_cast<float>(r.get<uint16_t>()) / 100 / cam.fx;
        } else if (c == 'L') {
            SceneLook look;
            look.range.swap(range);
            const double t = r.get<double>();
            look.columns = r.get<int32_t>(); look.rows = r.get<int32_t>();
            look.area.x0 = r.get<float>(); look.area.y0 = r.get<float>(); look.area.x1 = r.get<float>(); look.area.y1 = r.get<float>();
            if (look.columns < 0 || look.rows < 0 || look.columns > 4096 || look.rows > 4096) break;
            const size_t n = static_cast<size_t>(look.columns) * static_cast<size_t>(look.rows);
            r.bytes(look.surface, n);
            r.bytes(look.score, n);
            look.lights.resize(static_cast<size_t>(std::clamp(r.get<int32_t>(), 0, 1000)));
            for (SeenLight& l : look.lights) {
                l.box.x0 = r.get<float>(); l.box.y0 = r.get<float>(); l.box.x1 = r.get<float>(); l.box.y1 = r.get<float>();
                l.score = r.get<float>();
                l.colour = static_cast<LightColour>(r.get<int32_t>());
                l.colour_score = r.get<float>();
                l.arrow = static_cast<int8_t>(r.get<int32_t>());
            }
            if (!r.ok) break;
            const double begin = cpu();
            map.update(t, cam, pose, ego, {}, tracks, look);
            const double ms = cpu() - begin;
            const auto s = map.current();
            if (n) times.push_back(ms);
            if (!s) continue;
            write(out, *s, looks++, ms);
            if (ground && s->ground) {
                const GroundMap& g = *s->ground;
                const float head[6] = {g.cell, static_cast<float>(g.columns), static_cast<float>(g.rows), g.x, g.y, g.heading};
                std::fwrite(head, sizeof head, 1, ground);
                std::fwrite(g.surface.data(), 1, g.surface.size(), ground);
                std::fwrite(g.sure.data(), 1, g.sure.size(), ground);
            }
        } else { std::fprintf(stderr, "unknown entry '%c'\n", c); break; }
    }
    std::fclose(in);
    std::fclose(out);
    if (ground) std::fclose(ground);
    std::sort(times.begin(), times.end());
    if (!times.empty()) std::printf("%ld looks, update median %.2f ms, 99 %% %.2f ms, longest %.2f ms\n", looks, times[times.size() / 2],
                                    times[times.size() * 99 / 100], times.back());
    return r.ok ? 0 : 1;
}
