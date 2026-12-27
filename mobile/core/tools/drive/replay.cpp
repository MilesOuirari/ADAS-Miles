/**
 * Repeats tracking and warnings of recorded drives within seconds, without the
 * pictures. For changes in Tracker and Warner; everything before them stays as recorded.
 *
 *   drive_test ... --record <folder>/<drive>.rec       once for every drive
 *   replay <results folder> <every> <recordings...>    writes <results folder>/<drive>.csv
 *   evaluate.py <drives folder> <results folder>
 *
 * <every> N uses every Nth recorded picture: 1 = as recorded, 2 = half as many per second.
 */
#include "../../src/drive/state_math.hpp"
#include "recording.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

using namespace miles;

namespace {

/// The results of the last picture.
struct Seen {
    Time       t = -1e18;
    EgoMotion  ego;
    CameraPose pose;
    LaneState  lanes;
    std::vector<Track> tracks;
    uint32_t   lead_id = 0;
};

/// Moves them on to the time of `s`, as Engine::stateAt() does.
void compose(const Seen& seen, LiveState& s) {
    const float age = static_cast<float>(std::clamp(s.t - seen.t, -0.2, 1e6));
    s.pose = seen.pose;
    s.perf.age = age;
    if (!(age < 1.0f)) return;
    const bool speed_known = std::isfinite(s.ego.speed_sigma);
    s.lanes = seen.lanes;
    advance(s.lanes, speed_known ? s.ego.speed : 0, s.ego.yaw_rate, age);
    s.tracks = seen.tracks;
    for (Track& o : s.tracks) {
        if (speed_known && std::isfinite(seen.ego.speed_sigma)) advance(o, age, seen.ego, s.ego); else advance(o, age);
        o.reliable = o.reliable && o.unseen < 0.6f;
        o.ttc_reliable = o.ttc_reliable && o.unseen < 0.6f;
        if (o.id == seen.lead_id) s.lead_id = o.id;
    }
    std::stable_sort(s.tracks.begin(), s.tracks.end(), [](const Track& a, const Track& b) { return a.x < b.x; });
}

/// The columns of drive_test that evaluate.py needs.
void write(std::FILE* out, const LiveState& s) {
    const Track* lead = s.lead();
    std::fprintf(out, "%.4f,%.3f,%.3f,0,0,%.5f,%.5f,%d,%.6f,%u,%.2f,%.2f,%.2f,%.2f,%d,%d,%d,%u,", s.t, s.ego.speed, s.ego.speed_sigma,
                 s.pose.pitch, s.pose.yaw, s.pose.valid, s.lanes.curvature, lead ? lead->id : 0, lead ? lead->x : -1, lead ? lead->vx : 0,
                 lead ? lead->ttc : -1, lead ? lead->sigma_x : -1, lead ? lead->reliable : 0, static_cast<int>(s.alert.kind),
                 static_cast<int>(s.alert.level), s.alert.serial);
    for (const Track& k : s.tracks)
        std::fprintf(out, "%u:%d:%.1f:%.1f:%.1f:%d:%d;", k.id, static_cast<int>(k.cls), k.x, k.y, k.vx, k.reliable, k.in_path);
    std::fputc('\n', out);
}

bool replay(const std::string& path, const std::string& folder, int every) {
    std::ifstream in(path);
    const size_t name = path.rfind('/') + 1, dot = path.rfind('.');
    std::FILE* out = in ? std::fopen((folder + "/" + path.substr(name, dot > name ? dot - name : dot) + ".csv").c_str(), "w") : nullptr;
    if (!out) return false;
    std::fprintf(out, "t,speed,speed_sigma,slope,slope_valid,pitch,yaw,valid,curvature,lead,lead_x,lead_v,lead_ttc,lead_sigma,"
                      "lead_reliable,alert,level,serial,tracks\n");
    const VehicleShape car;
    WarningSettings settings;
    settings.lane_drift = true;
    Tracker tracker(car);
    Warner warner;
    warner.configure(settings, car.width);
    Seen seen;
    bool good = true;
    int pictures = 0;
    for (std::string line; good && std::getline(in, line);) {
        std::istringstream s(line);
        char kind = 0;
        s >> kind;
        if (kind == 'P' && pictures++ % every == 0) {
            TrackerInput i;
            good = recording::read(s, i);
            tracker.update(i.t, i.cam, i.pose, i.ego, i.lanes, i.detections);
            seen = {i.t, i.ego, i.pose, i.lanes, tracker.tracks(i.t), tracker.leadId()};
        } else if (kind == 'S') {
            LiveState state;
            s >> state.t;
            recording::get(s, state.ego);
            good = !s.fail();
            compose(seen, state);
            warner.update(state);
            write(out, state);
        }
    }
    return std::fclose(out) == 0 && good && pictures > 0;
}

} // namespace

int main(int argc, char** argv) {
    const int every = argc > 3 ? std::atoi(argv[2]) : 0;
    if (every < 1) {
        std::fprintf(stderr, "usage: replay <results folder> <every> <recordings...>\n");
        return 2;
    }
    int failed = 0;
    for (int i = 3; i < argc; ++i)
        if (!replay(argv[i], argv[1], every)) { std::fprintf(stderr, "cannot replay %s\n", argv[i]); ++failed; }
    return failed > 0;
}
