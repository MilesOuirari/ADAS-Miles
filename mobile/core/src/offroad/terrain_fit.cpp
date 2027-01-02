/// @file terrain_fit.cpp  Gives the relative depth of the network its size and bends it to the points of SLAM.
#include "terrain_grid.hpp"
#include <algorithm>
#include <cmath>

namespace miles::offroad {
namespace {

constexpr float kSureDepth = 0.10f;                ///< Largest relative error of a point that counts as known
constexpr float kUsefulDepth = 0.30f;              ///< A less certain one still helps, with its weight
constexpr float kNearest = 1, kFarthest = 40;      ///< Range of the known points [m]
constexpr size_t kLeastPoints = 15;
constexpr float kLargestRest = 0.25f;              ///< Above this the network and the points do not fit together
constexpr float kLargestRestOfAll = 0.40f;         ///< The same with the points that are not ground: trees far away lie on a line of their own
constexpr float kNetworkError = 0.10f;             ///< Of its 1 / distance after the fit, relative
constexpr float kBump = 0.3f, kClimb = 0.20f;      ///< A point higher above the plane of the car than kBump + kClimb * distance is not ground [m], [m/m]
constexpr float kLineFrom = 2.5f;                  ///< Nearer, the network bends away from its own straight line [m]
constexpr int   kLineLeast = 8;                    ///< With fewer points beyond that the near ones have to do
constexpr float kAlike = 4;                        ///< Points between 2 and 4 m, 4 and 8 m ...: together at most this many votes
constexpr float kPlaneNear = 2.5f, kPlaneFar = 15; ///< Where the plane on which the car stands is used [m]
constexpr float kPlaneError = 0.08f, kPlaneBend = 0.06f;           ///< Of its distance, relative; and how fast the ground leaves it [m/m]
constexpr float kPlaneVotes = 6;                   ///< All its places together count as so many points
constexpr float kSky = 1 / 80.0f;                  ///< 1 / distance below which there is nothing but sky and far hills [1/m]
constexpr float kBendWidth = 0.05f;                ///< How far a point bends, as a share of the width of the picture
constexpr float kBendMost = 0.5f;                  ///< Largest correction by one point, natural logarithm
constexpr float kBendDoubt = 0.5f;                 ///< Weight of "the network is right"
constexpr float kEdge = 0.08f;                     ///< Jump of 1 / distance between neighbours that is an edge, relative

struct Known {
    float column, row;                             ///< Place in the grid, middle of the first cell = 0
    float depth, ahead;                            ///< Of the network there; metres
    float error;                                   ///< Relative, of the point alone
    bool  ground;
};

/// One equation 1 / distance = a * depth + b.
struct Equation { float depth, near, error; bool point; };                 ///< error: relative; point: of SLAM, not from the plane of the car

/// Depth of the network between its cells; NaN next to the border or beside damaged numbers.
float between(const GroundLook& look, float column, float row) {
    const int c = static_cast<int>(std::floor(column)), r = static_cast<int>(std::floor(row));
    if (c < 0 || r < 0 || c + 1 >= look.depth_columns || r + 1 >= look.depth_rows) return NAN;
    const float a = column - static_cast<float>(c), b = row - static_cast<float>(r);
    const float* p = &look.depth[static_cast<size_t>(r) * static_cast<size_t>(look.depth_columns) + static_cast<size_t>(c)];
    const float* q = p + look.depth_columns;
    return (1 - b) * ((1 - a) * p[0] + a * p[1]) + b * ((1 - a) * q[0] + a * q[1]);
}

/// How much a ray of the picture falls per metre ahead, along the down axis of the car.
struct Falling {
    float x = 0, y = 0, z = 0;                     ///< Down axis in the axes of the camera: right, down, ahead
    const Intrinsics& cam;
    Falling(const SlamView& view, const V3* down) : cam(view.cam) {
        const Eye eye(view);
        const auto axes = bodyAxes(view.pose);
        const V3 d = down ? *down : V3{axes[2][0], axes[2][1], axes[2][2]};
        const auto dot = [&](const V3& a) { return static_cast<float>(a.x * d.x + a.y * d.y + a.z * d.z); };
        x = dot(eye.right); y = dot(eye.down); z = dot(eye.ahead);
    }
    float at(float u, float v) const { return (u - cam.cx) / cam.fx * x + (v - cam.cy) / cam.fy * y + z; }
};

std::vector<Known> knownPoints(const GroundLook& look, const SlamView& view, const Falling& falling) {
    std::vector<Known> known;
    known.reserve(view.points.size());
    const float across = static_cast<float>(look.depth_columns) / look.area.width(), down = static_cast<float>(look.depth_rows) / look.area.height();
    for (const SlamPoint& p : view.points) {
        if (!(p.depth >= kNearest && p.depth <= kFarthest && p.sigma < kUsefulDepth * p.depth)) continue;
        Known k{(p.u - look.area.x0) * across - 0.5f, (p.v - look.area.y0) * down - 0.5f, 0, p.depth, p.sigma / p.depth, true};
        k.depth = between(look, k.column, k.row);
        if (view.lens_height > 0) k.ground = view.lens_height - falling.at(p.u, p.v) * p.depth < kBump + kClimb * p.depth;
        if (std::isfinite(k.depth)) known.push_back(k);
    }
    return known;
}

/// The car stands on the ground: in the middle of the picture, near the car, the ground is where the plane of its wheels is.
void addPlane(const GroundLook& look, const SlamView& view, const Falling& falling, std::vector<Equation>& all) {
    if (!(view.lens_height > 0)) return;
    const size_t before = all.size();
    const int step = std::max(1, look.depth_rows / 28);
    for (const float share : {0.35f, 0.45f, 0.55f, 0.65f}) for (int r = look.depth_rows * 2 / 5; r < look.depth_rows; r += step) {
        const int c = static_cast<int>(share * static_cast<float>(look.depth_columns));
        const float u = look.area.x0 + (static_cast<float>(c) + 0.5f) * look.area.width() / static_cast<float>(look.depth_columns);
        const float v = look.area.y0 + (static_cast<float>(r) + 0.5f) * look.area.height() / static_cast<float>(look.depth_rows);
        const float near = falling.at(u, v) / view.lens_height, depth = look.depth[static_cast<size_t>(r) * static_cast<size_t>(look.depth_columns) + static_cast<size_t>(c)];
        if (!(near > 1 / kPlaneFar && near < 1 / kPlaneNear) || !std::isfinite(depth)) continue;
        all.push_back({depth, near, std::hypot(kPlaneError, kPlaneBend / (near * view.lens_height)), false});
    }
    const float alike = std::sqrt(std::max(1.0f, static_cast<float>(all.size() - before) / kPlaneVotes));
    for (size_t i = before; i < all.size(); ++i) all[i].error *= alike;
}

/// The points that decide about the line. Most of them lie close to the car, where there is most to see, but the ground farther
/// away is what the map is for: so every doubling of the distance has the same say.
void addPoints(const std::vector<Known>& known, std::vector<Equation>& all) {
    const auto octave = [](const Known& k) { return static_cast<size_t>(std::clamp(std::log2(k.ahead), 0.0f, 5.0f)); };
    int far = 0;
    for (const Known& k : known) far += k.ground && k.ahead >= kLineFrom;
    const float from = far >= kLineLeast ? kLineFrom : 0;
    std::array<float, 6> count{};
    for (const Known& k : known) if (k.ground && k.ahead >= from) ++count[octave(k)];
    for (const Known& k : known) {
        if (!k.ground || k.ahead < from) continue;
        all.push_back({k.depth, 1 / k.ahead, std::hypot(kNetworkError, k.error) * std::sqrt(std::max(1.0f, count[octave(k)] / kAlike)), true});
    }
}

float median(std::vector<float>& v) {
    const auto middle = v.begin() + static_cast<long>(v.size() / 2);
    std::nth_element(v.begin(), middle, v.end());
    return *middle;
}

/// Typical |error| of a * depth + b at the points, relative; 1.48 times the median is a standard deviation.
float restOf(const std::vector<Equation>& all, float a, float b) {
    std::vector<float> e;
    for (const Equation& q : all) if (q.point) e.push_back(std::fabs((a * q.depth + b) / q.near - 1));
    return e.empty() ? kInf : 1.48f * median(e);
}

/// The same for all sure points, ground or not.
float restOf(const std::vector<Known>& known, float a, float b) {
    std::vector<float> e;
    for (const Known& k : known) if (k.error < kSureDepth) e.push_back(std::fabs((a * k.depth + b) * k.ahead - 1));
    return e.empty() ? kInf : 1.48f * median(e);
}

/// How badly a * depth + b disagrees with an equation, in its own errors.
float off(const Equation& q, float a, float b) { return std::fabs((a * q.depth + b) / q.near - 1) / q.error; }

/// Straight line through all equations. What is far off the line counts little: a point may be wrong or lie on something else.
/// `plane`: how much the plane of the car counts at the beginning.
bool line(const std::vector<Equation>& all, float plane, float& a, float& b) {
    std::vector<float> trust, size;
    double middle = 0;
    for (const Equation& q : all) {
        trust.push_back(q.point ? 1 : plane);
        middle += static_cast<double>(q.depth) / static_cast<double>(all.size());
    }
    for (int round = 0; round < 12; ++round) {
        double w = 0, x = 0, y = 0, xx = 0, xy = 0;
        for (size_t i = 0; i < all.size(); ++i) {
            const double n = static_cast<double>(all[i].near), s = static_cast<double>(trust[i]) / (n * n * static_cast<double>(all[i].error * all[i].error));
            const double d = static_cast<double>(all[i].depth) - middle;
            w += s; x += s * d; y += s * n; xx += s * d * d; xy += s * d * n;
        }
        const double det = w * xx - x * x;
        if (!(det > 1e-9 * w * xx)) return false;                          // all at the same depth
        const double slope = (w * xy - x * y) / det;
        a = static_cast<float>(slope);
        b = static_cast<float>((y - slope * x) / w - slope * middle);
        size.clear();                              // the points alone say how well the network fits
        for (const Equation& q : all) if (q.point) size.push_back(off(q, a, b));
        if (size.empty()) break;
        const float scale = 1.5f * median(size) + 1e-6f;
        for (size_t i = 0; i < all.size(); ++i) trust[i] = 1 / (1 + (off(all[i], a, b) / scale) * (off(all[i], a, b) / scale));
    }
    return std::isfinite(a) && std::isfinite(b) && a > 0;
}

/// Uses the plane of the car as long as the points agree with it about as well as without it. They are measured; the plane is only
/// assumed, and where it should be there may be the own bonnet.
bool bestLine(const std::vector<Equation>& all, FittedDepth& out) {
    float a = 0, b = 0;
    const bool with = line(all, 1, out.a, out.b), without = line(all, 0, a, b);
    out.rest = with ? restOf(all, out.a, out.b) : kInf;
    const float rest = without ? restOf(all, a, b) : kInf;
    if (without && !(out.rest < 1.3f * rest + 0.02f)) { out.a = a; out.b = b; out.rest = rest; }
    return with || without;
}

/// What is left over at the known points is spread around them: near a point the distance is that of the point.
void bend(const std::vector<Known>& known, int columns, int rows, FittedDepth& out) {
    const float width = kBendWidth * static_cast<float>(columns), reach = 3.5f * width;
    const size_t cells = out.ahead.size();
    std::vector<float> sum(cells, 0.0f), weight(cells, kBendDoubt), across(static_cast<size_t>(columns));
    // A point beside an edge may belong to either side of it.
    const auto beside = [&](const Known& k) {
        const size_t i = static_cast<size_t>(k.row) * static_cast<size_t>(columns) + static_cast<size_t>(k.column), below = i + static_cast<size_t>(columns);
        return !(out.ahead[i] > 0 && out.ahead[i + 1] > 0 && out.ahead[below] > 0 && out.ahead[below + 1] > 0);
    };
    for (const Known& k : known) {
        if (beside(k)) continue;
        const float e = std::clamp(std::log(k.ahead * std::max(out.a * k.depth + out.b, 1 / (2 * kFarthest))), -kBendMost, kBendMost);
        const int c0 = std::max(0, static_cast<int>(k.column - reach)), c1 = std::min(columns - 1, static_cast<int>(k.column + reach));
        const int r0 = std::max(0, static_cast<int>(k.row - reach)), r1 = std::min(rows - 1, static_cast<int>(k.row + reach));
        const float trust = 1 / (1 + (k.error / kSureDepth) * (k.error / kSureDepth));
        const auto bell = [&](float d) { return std::exp(-d * d / (2 * width * width)); };
        for (int c = c0; c <= c1; ++c) across[static_cast<size_t>(c)] = bell(static_cast<float>(c) - k.column);
        for (int r = r0; r <= r1; ++r) {
            const float down = trust * bell(static_cast<float>(r) - k.row);
            const size_t line = static_cast<size_t>(r) * static_cast<size_t>(columns);
            for (int c = c0; c <= c1; ++c) {
                const float w = down * across[static_cast<size_t>(c)];
                sum[line + static_cast<size_t>(c)] += w * e;
                weight[line + static_cast<size_t>(c)] += w;
            }
        }
    }
    for (size_t i = 0; i < cells; ++i) if (out.ahead[i] > 0) out.ahead[i] *= std::exp(sum[i] / weight[i]);
}

/**
 * Takes out both sides of every jump. Between a near and a far thing the network paints a ramp that is not there.
 * On flat ground 1 / distance falls by the same amount from row to row, which at 15 m is already more than 8 % with the small
 * network. So that amount, found in the picture itself, is allowed on top.
 */
void cutEdges(const std::vector<float>& near, int columns, int rows, FittedDepth& out) {
    std::vector<float> fall;
    for (int r = rows / 2; r + 1 < rows; r += 2) for (int c = 0; c < columns; c += 4) {
        const size_t i = static_cast<size_t>(r) * static_cast<size_t>(columns) + static_cast<size_t>(c);
        if (out.ahead[i] > 0 && out.ahead[i + static_cast<size_t>(columns)] > 0) fall.push_back(near[i + static_cast<size_t>(columns)] - near[i]);
    }
    const float ground = fall.empty() ? 0 : std::max(0.0f, median(fall));
    std::vector<uint8_t> cut(near.size(), 0);
    const auto look = [&](size_t i, size_t j, float allowed) {
        if (!(near[i] > kSky) && !(near[j] > kSky)) return;
        if (std::fabs(near[i] - near[j]) > kEdge * std::min(std::max(near[i], kSky), std::max(near[j], kSky)) + allowed) cut[i] = cut[j] = 1;
    };
    for (int r = 0; r < rows; ++r) for (int c = 0; c < columns; ++c) {
        const size_t i = static_cast<size_t>(r) * static_cast<size_t>(columns) + static_cast<size_t>(c);
        if (c + 1 < columns) look(i, i + 1, 0.5f * ground);
        if (r + 1 < rows) look(i, i + static_cast<size_t>(columns), 2 * ground);
    }
    for (size_t i = 0; i < cut.size(); ++i) if (cut[i]) out.ahead[i] = 0;
}

void cutSky(const GroundLook& look, FittedDepth& out) {
    if (look.kind.empty()) return;
    for (int r = 0; r < look.depth_rows; ++r) for (int c = 0; c < look.depth_columns; ++c) {
        const size_t k = static_cast<size_t>((2 * r + 1) * look.kind_rows / (2 * look.depth_rows)) * static_cast<size_t>(look.kind_columns) +
                         static_cast<size_t>((2 * c + 1) * look.kind_columns / (2 * look.depth_columns));
        if (look.kind[k] == static_cast<uint8_t>(GroundKind::SKY)) out.ahead[static_cast<size_t>(r) * static_cast<size_t>(look.depth_columns) + static_cast<size_t>(c)] = 0;
    }
}

} // namespace

bool fitDepth(const GroundLook& look, const SlamView& view, FittedDepth& out, const V3* down) {
    out = {};
    const size_t cells = static_cast<size_t>(std::max(0, look.depth_columns)) * static_cast<size_t>(std::max(0, look.depth_rows));
    if (look.depth_columns < 4 || look.depth_rows < 4 || look.depth.size() != cells || !(look.area.width() > 0 && look.area.height() > 0)) return false;
    if (!(view.cam.fx > 0 && view.cam.fy > 0)) return false;
    const Falling falling(view, down);
    std::vector<Known> known = knownPoints(look, view, falling);
    for (const Known& k : known) out.points += k.error < kSureDepth;
    if (out.points < static_cast<int>(kLeastPoints)) return false;
    // First with what may be ground. If the rest then lies somewhere else, a steep slope begins ahead and was taken for trees.
    bool good = false;
    for (const bool any : {false, true}) {
        if (any) for (Known& k : known) k.ground = true;
        std::vector<Equation> all;
        addPoints(known, all);
        addPlane(look, view, falling, all);
        good = all.size() >= 4 && bestLine(all, out) && out.rest <= kLargestRest && restOf(known, out.a, out.b) <= kLargestRestOfAll;
        if (good) break;
    }
    if (!good) return false;

    std::vector<float> near(cells);
    out.ahead.assign(cells, 0.0f);
    for (size_t i = 0; i < cells; ++i) {
        near[i] = std::isfinite(look.depth[i]) ? out.a * look.depth[i] + out.b : 0;
        if (near[i] > kSky) out.ahead[i] = 1 / near[i];
    }
    cutSky(look, out);
    cutEdges(near, look.depth_columns, look.depth_rows, out);
    bend(known, look.depth_columns, look.depth_rows, out);
    return true;
}

} // namespace miles::offroad
