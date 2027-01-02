#ifndef MILES_TOOLS_OFFROAD_OUTPUT_HPP
#define MILES_TOOLS_OFFROAD_OUTPUT_HPP

/// Files for looking at: everything the screen gets as .csv, the recorded way as .csv and as a picture, the map of the ground.
#include "miles/offroad.hpp"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace output {

using namespace miles;

constexpr double kDegree = 0.017453292519943295;

class States {
public:
    explicit States(const std::string& path) : f_(std::fopen(path.c_str(), "w")) {
        if (f_) std::fprintf(f_, "t,side,nose,tilt_sigma,zeroed,slam_state,piece,speed,speed_sigma,size_sigma,standing,sliding,points,way_state,arrow,arrow_sigma,left,aside,way_sigma,bend,bend_in,recorded,going_back,"
                                 "place_known,lat,lon,altitude,heading,place_sigma,estimated,climbed,pictures_per_second,slam_ms,lost,ground_per_second\n");
    }
    ~States() { if (f_) std::fclose(f_); }
    States(const States&) = delete;
    States& operator=(const States&) = delete;
    /// Angles in degrees here, unknown = empty.
    void add(const OffRoadState& s) {
        double p[OR_SIZE];
        packOffRoad(s, p);
        if (!f_) return;
        for (const int i : {OR_SIDE, OR_NOSE, OR_TILT_SIGMA, OR_ARROW, OR_ARROW_SIGMA, OR_BEND, OR_HEADING}) p[i] /= kDegree;
        std::fprintf(f_, "%.3f", p[OR_TIME]);
        for (int i = OR_TIME + 1; i < OR_SIZE; ++i) {
            if (std::isnan(p[i])) std::fprintf(f_, ",");
            else if (i == OR_LAT || i == OR_LON) std::fprintf(f_, ",%.8f", p[i]);
            else std::fprintf(f_, ",%.6g", p[i]);
        }
        std::fprintf(f_, "\n");
    }
private:
    FILE* f_;
};

struct Driven { float x, y, heading; WayState state; float arrow; bool estimated; };        ///< Where the car was on the way back, way axes

inline void wayCsv(const std::string& path, const WayLine& l) {
    FILE* const f = std::fopen(path.c_str(), "w");
    if (!f) return;
    std::vector<char> home(l.points.size(), 0);
    for (const uint32_t i : l.home) home[i] = 1;
    std::fprintf(f, "x,y,down,sigma,side,nose,estimated,gap,home\n");
    for (size_t i = 0; i < l.points.size(); ++i) {
        const WayPoint& p = l.points[i];
        std::fprintf(f, "%.2f,%.2f,%.2f,%.2f,%.1f,%.1f,%d,%d,%d\n", static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.down), static_cast<double>(p.sigma), static_cast<double>(p.side) / kDegree, static_cast<double>(p.nose) / kDegree, p.estimated, p.gap, home[i]);
    }
    std::fclose(f);
}

/// Blue: recorded with GPS, orange: without, thick green: the way that leads home, black: the car going back, red: its arrows.
inline void waySvg(const std::string& path, const WayLine& l, const std::vector<Driven>& back) {
    if (l.points.empty()) return;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    const auto reach = [&](float x, float y) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); };
    for (const WayPoint& p : l.points) reach(p.x, p.y);
    for (const Driven& d : back) reach(d.x, d.y);
    x0 -= 10; y0 -= 10; x1 += 10; y1 += 10;
    const double size = 1000.0 / static_cast<double>(std::max(x1 - x0, y1 - y0)), w = static_cast<double>(y1 - y0) * size, h = static_cast<double>(x1 - x0) * size;
    FILE* const f = std::fopen(path.c_str(), "w");
    if (!f) return;
    const auto sx = [&](float y) { return static_cast<double>(y - y0) * size; };            // x of the way axes points up
    const auto sy = [&](float x) { return static_cast<double>(x1 - x) * size; };
    const auto line = [&](float xa, float ya, float xb, float yb, const char* colour, double wide) {
        std::fprintf(f, "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\" stroke-width=\"%.1f\" stroke-linecap=\"round\"/>\n", sx(ya), sy(xa), sx(yb), sy(xb), colour, wide);
    };
    std::fprintf(f, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.0f\" height=\"%.0f\" font-family=\"sans-serif\" font-size=\"14\">\n<rect width=\"100%%\" height=\"100%%\" fill=\"white\"/>\n", w, h);
    for (size_t i = 1; i < l.home.size(); ++i) { const WayPoint &a = l.points[l.home[i - 1]], &b = l.points[l.home[i]]; line(a.x, a.y, b.x, b.y, "#9fe0a0", 9); }
    for (size_t i = 1; i < l.points.size(); ++i) {
        const WayPoint &a = l.points[i - 1], &b = l.points[i];
        line(a.x, a.y, b.x, b.y, b.gap ? "#cccccc" : b.estimated ? "#e08020" : "#2060d0", b.gap ? 1 : 2.5);
    }
    for (size_t i = 1; i < back.size(); ++i) line(back[i - 1].x, back[i - 1].y, back[i].x, back[i].y, "#000000", 1.5);
    for (size_t i = 0; i < back.size(); i += 20) {
        const Driven& d = back[i];
        if (!std::isfinite(d.arrow)) continue;
        const float to = d.heading + d.arrow;
        line(d.x, d.y, d.x + 5 * std::cos(to), d.y + 5 * std::sin(to), d.state == WayState::BESIDE ? "#c000c0" : "#e02020", 1.5);
    }
    std::fprintf(f, "<circle cx=\"%.1f\" cy=\"%.1f\" r=\"7\" fill=\"#208020\"/>\n", sx(l.points[0].y), sy(l.points[0].x));
    std::fprintf(f, "<line x1=\"20\" y1=\"20\" x2=\"%.1f\" y2=\"20\" stroke=\"black\" stroke-width=\"2\"/><text x=\"20\" y=\"38\">50 m</text>\n", 20 + 50 * size);
    if (l.north_known) std::fprintf(f, "<line x1=\"40\" y1=\"90\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"black\" stroke-width=\"2\"/><text x=\"34\" y=\"115\">north</text>\n", 40 + 30 * std::sin(static_cast<double>(l.north)), 90 - 30 * std::cos(static_cast<double>(l.north)));
    std::fprintf(f, "</svg>\n");
    std::fclose(f);
}

/// Every cell that is known, and a picture: green easy, yellow slow, orange soft, dark green plants, red hard; darker = steeper.
inline void ground(const std::string& prefix, const TerrainSheet& s) {
    if (FILE* const f = std::fopen((prefix + "_ground.csv").c_str(), "w")) {
        std::fprintf(f, "x,y,up,sigma,slope,step,rough,kind,sure,looks,flags\n");
        for (int r = 0; r < s.rows; ++r) for (int c = 0; c < s.columns; ++c) {
            const TerrainCell& q = s.cells[static_cast<size_t>(r) * static_cast<size_t>(s.columns) + static_cast<size_t>(c)];
            if (!q.flags && !q.looks) continue;
            std::fprintf(f, "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d\n", s.x + (c + 0.5) * static_cast<double>(s.cell), s.y + (r + 0.5) * static_cast<double>(s.cell), static_cast<double>(q.up), static_cast<double>(q.sigma),
                         static_cast<double>(q.slope), static_cast<double>(q.step), static_cast<double>(q.rough), q.kind, q.sure, q.looks, q.flags);
        }
        std::fclose(f);
    }
    if (FILE* const f = std::fopen((prefix + "_ground.ppm").c_str(), "wb")) {
        static const unsigned char colours[6][3] = {{90, 200, 90}, {230, 220, 90}, {240, 150, 40}, {30, 110, 50}, {220, 50, 40}, {120, 170, 255}};
        std::fprintf(f, "P6\n%d %d\n255\n", s.rows, s.columns);
        for (int c = s.columns; c-- > 0;) for (int r = 0; r < s.rows; ++r) {                // x up, y to the right
            const TerrainCell& q = s.cells[static_cast<size_t>(r) * static_cast<size_t>(s.columns) + static_cast<size_t>(c)];
            unsigned char p[3] = {255, 255, 255};
            if (q.flags & TerrainCell::HIDDEN) p[0] = p[1] = p[2] = 60;
            else if (q.flags || q.looks) {
                const float dark = 1 - std::min(0.6f, std::isfinite(q.slope) ? q.slope : 0);
                for (int k = 0; k < 3; ++k) p[k] = static_cast<unsigned char>(dark * static_cast<float>(q.kind < 6 ? colours[q.kind][k] : 180));
            }
            std::fwrite(p, 1, 3, f);
        }
        std::fclose(f);
    }
}

} // namespace output

#endif
