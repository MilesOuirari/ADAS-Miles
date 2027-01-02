/**
 * Plays a recorded off-road drive and writes what the driver would have seen: tilt, way back, height, the map of the ground.
 *
 *   offroad_drive --drive FOLDER --out PREFIX [options]
 *     --start S --end S     clock of the drive; +S counts from its first sample
 *     --back S              the driver asks for the way back at this time
 *     --no-gps [FROM TO]    without fixes, or without them in between; may be given several times
 *     --no-gyro --no-air    as a phone without gyroscope or barometer
 *     --poses FILE          SLAM from a file: slam.csv of the recorder, what slam_drive writes with --poses, or a track t,x,y,z,qw,qx,qy,qz
 *                           Without it the way back lives from GPS alone, also if the folder has a slam.csv
 *     --pictures W H FX FY CX CY     whole chain with SLAM: raw yuv420p pictures of frames.csv from the standard input
 *     --turn X Y Z          of the camera against the motion sensors, camera axes, degrees (SlamSetup::turn)
 *     --ground FILE         ground network, only with --pictures
 *     --way FILE            file of the way; an old one goes on (default: none)
 *
 *   ffmpeg -i FOLDER/cam0/%06d.jpg -f rawvideo -pix_fmt yuv420p - | offroad_drive --drive FOLDER --pictures 960 600 369 369 480 300 --out a
 *   (recorder: ffmpeg -f concat -safe 0 -i list_of_its_videos.txt ...)
 *
 * Writes PREFIX.csv (everything the screen gets, 10 per second, degrees), PREFIX_way.csv, PREFIX_way.svg, and with a map of the ground
 * PREFIX_ground.csv and PREFIX_ground.ppm.
 */
#include "miles/offroad.hpp"
#include "miles/picture.hpp"
#include "../../src/offroad/climb.hpp"
#include "offroad_folder.hpp"
#include "offroad_output.hpp"
#include <chrono>
#include <cstring>
#include <memory>

using namespace miles;
using folder::Sample;
using output::kDegree;

namespace {

/// What plays the drive: the whole OffRoad, or its parts with SLAM from a file.
struct Chain {
    virtual ~Chain() = default;
    virtual void feed(const Sample& s) = 0;
    virtual bool at(Time t, OffRoadState& out) = 0;
    virtual void goBack() = 0;
    virtual std::shared_ptr<const WayLine> line() = 0;
};

struct Whole : Chain {
    OffRoad road;
    explicit Whole(const OffRoadConfig& c) { road.start(c); }
    void feed(const Sample& s) override {
        if (s.kind == Sample::ACCEL) road.accel(s.t, s.v);
        if (s.kind == Sample::GYRO) road.gyro(s.t, s.v);
        if (s.kind == Sample::GPS) road.gps(s.fix);
        if (s.kind == Sample::AIR) road.pressure(s.t, s.hpa);
    }
    bool at(Time t, OffRoadState& out) override { return road.at(t, out); }
    void goBack() override { road.goBack(true); }
    std::shared_ptr<const WayLine> line() override { return road.line(); }
};

struct Stored : Chain {
    const folder::Drive& drive;
    TiltMeter tilt;
    WayMemory way;
    offroad::Climb climb;
    GpsFix fix;
    Time beat = -1e18;
    Stored(const folder::Drive& d, const OffRoadConfig& c) : drive(d) { way.open(c.way_file); }
    SlamPose pose(Time t) const {
        const SlamPose p = drive.at(t);
        if (offroad::placed(p)) return p;
        SlamPose h = tilt.held(t);
        h.state = p.state;
        return h;
    }
    void feed(const Sample& s) override {
        if (s.kind == Sample::ACCEL) tilt.accel(s.t, s.v);
        if (s.kind == Sample::GYRO) tilt.gyro(s.t, s.v);
        if (s.kind == Sample::GPS) { tilt.gps(s.fix); way.gps(s.fix, pose(s.t)); climb.gps(s.fix); fix = s.fix; }
        if (s.kind == Sample::AIR) climb.pressure(s.t, static_cast<double>(s.hpa));
        if (s.t < beat + 0.1) return;
        beat = s.t;
        const SlamPose p = pose(s.t);
        tilt.slam(p);
        const Tilt lean = tilt.at(s.t);
        if (std::isfinite(lean.sigma)) way.setLean(lean.side, lean.nose);
        way.add(p);
    }
    bool at(Time t, OffRoadState& s) override {
        const SlamPose p = pose(t);
        s = OffRoadState();
        s.t = t; s.tilt = tilt.at(t); s.pose = drive.at(t); s.way = way.guide(p); s.place = way.onMap(p); s.recorded = way.length();
        s.climbed_known = climb.known(); s.climbed = static_cast<float>(climb.up()); s.standing = tilt.standing();
        if (offroad::sized(p)) { s.speed = std::hypot(p.speed[0], p.speed[1], p.speed[2]); s.speed_sigma = p.speed_sigma; }
        else if (fix.has_speed && t - fix.t < 3) { s.speed = fix.speed; s.speed_sigma = 0.5f; }
        return true;
    }
    void goBack() override { way.goBack(true); }
    std::shared_ptr<const WayLine> line() override { return way.line(); }
};

/// Raw pictures from the standard input, in the order of frames.csv.
struct Pictures {
    Intrinsics cam;
    std::vector<uint8_t> bytes;
    bool next(Picture& p) {
        const int w = cam.width, h = cam.height, cw = (w + 1) / 2, ch = (h + 1) / 2;
        const size_t y = static_cast<size_t>(w) * static_cast<size_t>(h), uv = static_cast<size_t>(cw) * static_cast<size_t>(ch);
        bytes.resize(y + 2 * uv);
        if (std::fread(bytes.data(), 1, bytes.size(), stdin) != bytes.size()) return false;
        p.cam = cam;
        p.width = w; p.height = h; p.y_stride = w; p.uv_stride = cw; p.uv_step = 1;
        p.y = bytes.data(); p.u = p.y + y; p.v = p.u + uv;
        return true;
    }
};

double share(std::vector<double> v, double q) {
    if (v.empty()) return NAN;
    std::sort(v.begin(), v.end());
    return v[static_cast<size_t>(q * static_cast<double>(v.size() - 1))];
}

} // namespace

int main(int argc, char** argv) {
    std::map<std::string, std::string> o;
    std::vector<std::pair<double, double>> no_gps;
    Pictures pictures;
    bool gyro = true, air = true;
    Vec3 turn;
    const auto number = [&](int i) { return i < argc ? std::atof(argv[i]) : 0; };
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--no-gyro") gyro = false;
        else if (a == "--no-air") air = false;
        else if (a == "--no-gps") {
            if (i + 2 < argc && argv[i + 1][0] != '-' && argv[i + 2][0] != '-') { no_gps.push_back({number(i + 1), number(i + 2)}); i += 2; }
            else no_gps.push_back({-1e18, 1e18});
        } else if (a == "--pictures" && i + 6 < argc) {
            pictures.cam.width = static_cast<int>(number(i + 1)); pictures.cam.height = static_cast<int>(number(i + 2));
            pictures.cam.fx = static_cast<float>(number(i + 3)); pictures.cam.fy = static_cast<float>(number(i + 4));
            pictures.cam.cx = static_cast<float>(number(i + 5)); pictures.cam.cy = static_cast<float>(number(i + 6));
            i += 6;
        } else if (a == "--turn" && i + 3 < argc) {
            turn = {static_cast<float>(number(i + 1) * kDegree), static_cast<float>(number(i + 2) * kDegree), static_cast<float>(number(i + 3) * kDegree)};
            i += 3;
        } else if (i + 1 < argc) { o[a] = argv[i + 1]; ++i; }
    }
    folder::Drive drive;
    if (!o.count("--drive") || !o.count("--out") || pictures.cam.width < 0 || pictures.cam.width > 8192 || pictures.cam.height < 0 || pictures.cam.height > 8192) { std::fprintf(stderr, "usage: see offroad_drive.cpp\n"); return 2; }
    if (!drive.read(o["--drive"])) { std::fprintf(stderr, "no samples in %s\n", o["--drive"].c_str()); return 1; }
    if (o.count("--poses") && !drive.readPoses(o["--poses"])) { std::fprintf(stderr, "no poses in %s\n", o["--poses"].c_str()); return 1; }
    const double first = drive.samples.front().t;
    const auto time = [&](const char* name, double other) { const auto i = o.find(name); return i == o.end() ? other : i->second[0] == '+' ? first + std::atof(i->second.c_str()) : std::atof(i->second.c_str()); };
    const double start = time("--start", first), end = time("--end", 1e18), back = time("--back", 1e18);

    OffRoadConfig config;
    config.way_file = o["--way"];
    config.ground_model = o["--ground"];
    config.slam.step_by_step = true;
    config.slam.turn = turn;
    const bool seeing = pictures.cam.width >= 16 && pictures.cam.height >= 16;
    Whole* whole = nullptr;
    std::unique_ptr<Chain> chain;
    if (!drive.poses.empty() && !seeing) chain = std::make_unique<Stored>(drive, config);
    else chain.reset(whole = new Whole(config));

    output::States states(o["--out"] + ".csv");
    std::vector<output::Driven> driven;
    std::vector<double> side, nose;
    std::map<int, int> way_states, slam_states;
    double shown = -1e18, arrived = -1, lowest = 1e9, highest = -1e9, from = -1, to = 0;
    size_t frame = 0;
    bool asked = false;
    OffRoadState s;
    const auto begun = std::chrono::steady_clock::now();
    for (const Sample& sample : drive.samples) {
        // A picture is shown when the samples of its exposure are there.
        while (seeing && frame < drive.frames.size() && drive.frames[frame].t + 0.1 < sample.t) {
            Picture p;
            if (!pictures.next(p)) { frame = drive.frames.size(); break; }
            p.t = drive.frames[frame].t;
            if (p.t >= start && p.t <= end) {
                whole->road.offer(p, drive.frames[frame].exposure, drive.frames[frame].readout);
                Image image;
                if (whole->road.wantsImage(p.t) && convert(p, 960, image)) whole->road.look(image, image.cam.cy);
            }
            ++frame;
        }
        if (sample.t < start || sample.t > end) continue;
        if (!asked && sample.t >= back) { chain->goBack(); asked = true; }
        const bool hidden = std::any_of(no_gps.begin(), no_gps.end(), [&](const auto& g) { return sample.t >= g.first && sample.t <= g.second; });
        if ((sample.kind == Sample::GPS && hidden) || (sample.kind == Sample::GYRO && !gyro) || (sample.kind == Sample::AIR && !air)) continue;
        chain->feed(sample);
        if (sample.t < shown + 0.1 || !chain->at(sample.t, s)) continue;
        shown = sample.t;
        if (from < 0) from = shown;
        to = shown;
        states.add(s);
        ++slam_states[static_cast<int>(s.pose.state)];
        if (std::isfinite(s.tilt.sigma)) { side.push_back(std::fabs(static_cast<double>(s.tilt.side)) / kDegree); nose.push_back(std::fabs(static_cast<double>(s.tilt.nose)) / kDegree); }
        if (s.climbed_known) { lowest = std::min(lowest, static_cast<double>(s.climbed)); highest = std::max(highest, static_cast<double>(s.climbed)); }
        if (!asked) continue;
        ++way_states[static_cast<int>(s.way.state)];
        if (s.way.state == WayState::ARRIVED && arrived < 0) arrived = shown;
        const auto l = chain->line();
        const bool arrow = s.way.state == WayState::ON_WAY || s.way.state == WayState::BESIDE;
        driven.push_back({l->car_x, l->car_y, l->car_heading, s.way.state, arrow ? s.way.arrow : NAN, s.way.estimated});
    }
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();

    const auto line = chain->line();
    output::wayCsv(o["--out"] + "_way.csv", *line);
    output::waySvg(o["--out"] + "_way.svg", *line, driven);
    if (whole) if (const auto sheet = whole->road.terrain()) output::ground(o["--out"], *sheet);

    static const char* const kSlam[] = {"off", "starting", "tracking", "coasting", "lost"};
    static const char* const kWay[] = {"empty", "forward", "on the way", "beside", "unsure", "arrived"};
    std::printf("%.0f s played in %.1f s\n", to - from, took);
    std::printf("lean to the side %.1f / %.1f / %.1f deg, along %.1f / %.1f / %.1f deg (half of the time below, 90 %%, most)\n", share(side, .5), share(side, .9), share(side, 1), share(nose, .5), share(nose, .9), share(nose, 1));
    if (highest >= lowest) std::printf("height against the start from %.1f to %.1f m\n", lowest, highest);
    size_t gaps = 0, estimated = 0;
    for (const WayPoint& p : line->points) { gaps += p.gap; estimated += p.estimated; }
    std::printf("way: %.0f m, %zu points, %zu of them without GPS, %zu gaps\n", s.recorded, line->points.size(), estimated, gaps);
    std::printf("SLAM:");
    for (const auto& k : slam_states) std::printf(" %s %d", kSlam[k.first], k.second);
    std::printf("\n");
    if (asked) {
        std::printf("way back:");
        for (const auto& k : way_states) std::printf(" %s %d", kWay[k.first], k.second);
        if (arrived > 0) std::printf(", arrived after %.0f s\n", arrived - back); else std::printf(", not arrived, %.0f m left\n", static_cast<double>(s.way.left));
    }
    return 0;
}
