#ifndef MILES_OFFROAD_VEC_HPP
#define MILES_OFFROAD_VEC_HPP

/// @file vec.hpp
/// @brief The little geometry that tilt, place and way need.

#include "miles/slam.hpp"
#include "miles/types.hpp"
#include <algorithm>
#include <cmath>

namespace miles::offroad {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegree = kPi / 180;
constexpr double kGravity = 9.81;

inline double sq(double v) { return v * v; }
/// Into -pi .. pi.
inline double wrap(double a) { return std::remainder(a, 2 * kPi); }
/// Share of a new value in a low-pass filter with time constant `time`.
inline double share(double dt, double time) { return 1 - std::exp(-dt / time); }

struct D3 {
    double x = 0, y = 0, z = 0;
    D3() = default;
    D3(double a, double b, double c) : x(a), y(b), z(c) {}
    explicit D3(const Vec3& v) : x(v.x), y(v.y), z(v.z) {}
    D3 operator+(const D3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    D3 operator-(const D3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    D3 operator*(double s) const { return {x * s, y * s, z * s}; }
    double dot(const D3& o) const { return x * o.x + y * o.y + z * o.z; }
    D3 cross(const D3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    double norm() const { return std::sqrt(dot(*this)); }
    D3 unit() const { const double n = norm(); return n > 1e-12 ? *this * (1 / n) : D3(0, 0, 1); }
    bool finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
};

inline bool finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

/// `v` turned about the axis `turn` by its length [rad].
inline D3 turned(const D3& v, const D3& turn) {
    const double a = turn.norm();
    if (a < 1e-9) return v + turn.cross(v);
    const D3 k = turn * (1 / a);
    return v * std::cos(a) + k.cross(v) * std::sin(a) + k * (k.dot(v) * (1 - std::cos(a)));
}

/// Flat place with a direction: a turn clockwise (x ahead, y right) and a shift. Maps one set of ground axes into another.
struct Flat {
    double turn = 0, x = 0, y = 0;
    void apply(double px, double py, double& ox, double& oy) const {
        const double c = std::cos(turn), s = std::sin(turn);
        ox = c * px - s * py + x;
        oy = s * px + c * py + y;
    }
    Flat back() const {
        const double c = std::cos(turn), s = std::sin(turn);
        return {-turn, -(c * x + s * y), s * x - c * y};
    }
    /// First `o`, then this.
    Flat after(const Flat& o) const {
        Flat r;
        r.turn = wrap(turn + o.turn);
        apply(o.x, o.y, r.x, r.y);
        return r;
    }
};

/// Latitude and longitude as metres north and east of an origin. The same numbers for the same place on every day, which is what counts here.
struct MapMetres {
    double lat = 0, lon = 0;
    double north_m = 111320, east_m = 111320;       ///< Per degree
    bool   set = false;

    void begin(double lat0, double lon0) {
        const double p = lat0 * kDegree, e2 = 0.00669437999014, a = 6378137.0, w = 1 - e2 * sq(std::sin(p));
        lat = lat0; lon = lon0; set = true;
        north_m = kDegree * a * (1 - e2) / (w * std::sqrt(w));
        east_m  = kDegree * a * std::max(1e-3, std::cos(p)) / std::sqrt(w);
    }
    void to(double la, double lo, double& north, double& east) const {
        north = (la - lat) * north_m;
        east  = std::remainder(lo - lon, 360.0) * east_m;
    }
    void from(double north, double east, double& la, double& lo) const {
        la = lat + north / north_m;
        lo = std::remainder(lon + east / east_m, 360.0);
    }
};

/// Radius that holds 68 % of the places (what Android calls accuracy) -> standard deviation along one axis.
constexpr double kOneAxis = 0.66;
constexpr double kNoAccuracy = 20;                  ///< When a fix does not tell [m]

inline bool usable(const GpsFix& f) {
    return std::isfinite(f.t) && std::isfinite(f.lat) && std::isfinite(f.lon) && std::fabs(f.lat) <= 90 && std::fabs(f.lon) <= 360 && !(f.lat == 0 && f.lon == 0);
}
inline double accuracyOf(const GpsFix& f) { return std::isfinite(f.accuracy) && f.accuracy > 0 ? std::max(1.0f, f.accuracy) : kNoAccuracy; }

/// The pose tells where the car is, not only how it is turned. STARTING may mean both: without a sigma it knows nothing yet.
inline bool placed(const SlamPose& p) {
    return (p.state == SlamState::TRACKING || p.state == SlamState::COASTING || p.state == SlamState::STARTING) && std::isfinite(p.heading_sigma) && std::isfinite(p.place_sigma);
}
/// And its metres are metres: while STARTING they may be twice as long as true ones.
inline bool sized(const SlamPose& p) { return placed(p) && p.state != SlamState::STARTING; }

} // namespace miles::offroad

#endif
