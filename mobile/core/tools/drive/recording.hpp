#ifndef MILES_TOOLS_DRIVE_RECORDING_HPP
#define MILES_TOOLS_DRIVE_RECORDING_HPP

/**
 * What the detector saw during a drive, as text: enough to repeat tracking and
 * warnings within seconds. drive_test writes it, replay reads it.
 *
 *   P <time> <camera> <pose> <own motion> <left line> <right line> <lane> <count> <detections>
 *   S <time> <own motion>          a moment in which the display asked for the state
 */
#include "miles/engine.hpp"
#include <cstdio>
#include <cstdlib>
#include <istream>
#include <string>

namespace recording {

using namespace miles;

inline void put(std::FILE* f, const EgoMotion& e) {
    std::fprintf(f, " %.9g %.9g %.9g %.9g %.9g %.9g", e.speed, e.speed_sigma, e.accel, e.yaw_rate, e.pitch_offset, e.lateral);
}
inline void put(std::FILE* f, const LaneLine& l) {
    std::fprintf(f, " %.9g %.9g %.9g %.9g %.9g %.9g %.9g", l.c0, l.c1, l.c2, l.c3, l.x_begin, l.x_end, l.confidence);
}

inline void write(std::FILE* f, const TrackerInput& i) {
    const Intrinsics& c = i.cam;
    const CameraPose& p = i.pose;
    std::fprintf(f, "P %.6f %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d", i.t, c.width, c.height, c.fx, c.fy, c.cx, c.cy,
                 p.pitch, p.yaw, p.roll, p.height, p.progress, p.valid);
    put(f, i.ego);
    put(f, i.lanes.left);
    put(f, i.lanes.right);
    std::fprintf(f, " %.9g %.9g %d %zu", i.lanes.width, i.lanes.curvature, i.lanes.valid, i.detections.size());
    for (const Detection& d : i.detections)
        std::fprintf(f, " %d %.6g %.7g %.7g %.7g %.7g %d %d", static_cast<int>(d.cls), d.score, d.box.x0, d.box.y0, d.box.x1, d.box.y1,
                     d.truncated, d.from_crop);
    std::fputc('\n', f);
}
inline void write(std::FILE* f, Time t, const EgoMotion& e) {
    std::fprintf(f, "S %.6f", t);
    put(f, e);
    std::fputc('\n', f);
}

/// Streams do not read "inf".
inline float number(std::istream& s) {
    std::string word;
    s >> word;
    return std::strtof(word.c_str(), nullptr);
}
inline void get(std::istream& s, EgoMotion& e) {
    for (float* v : {&e.speed, &e.speed_sigma, &e.accel, &e.yaw_rate, &e.pitch_offset, &e.lateral}) *v = number(s);
}
inline void get(std::istream& s, LaneLine& l) { s >> l.c0 >> l.c1 >> l.c2 >> l.c3 >> l.x_begin >> l.x_end >> l.confidence; }

/// What follows after the "P". False if the line is damaged.
inline bool read(std::istream& s, TrackerInput& i) {
    size_t count = 0;
    s >> i.t >> i.cam.width >> i.cam.height >> i.cam.fx >> i.cam.fy >> i.cam.cx >> i.cam.cy;
    s >> i.pose.pitch >> i.pose.yaw >> i.pose.roll >> i.pose.height >> i.pose.progress >> i.pose.valid;
    get(s, i.ego);
    get(s, i.lanes.left);
    get(s, i.lanes.right);
    s >> i.lanes.width >> i.lanes.curvature >> i.lanes.valid >> count;
    i.ego.t = i.t;
    if (!s || count > 1000) return false;
    i.detections.resize(count);
    for (Detection& d : i.detections) {
        int cls = 0;
        s >> cls >> d.score >> d.box.x0 >> d.box.y0 >> d.box.x1 >> d.box.y1 >> d.truncated >> d.from_crop;
        d.cls = static_cast<ObjClass>(cls);
    }
    return !s.fail();
}

} // namespace recording

#endif
