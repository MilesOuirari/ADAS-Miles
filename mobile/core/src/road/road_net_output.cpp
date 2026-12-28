#include "road_net_output.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace miles {
namespace road_net {
namespace {

constexpr float kTrained = 0.2f;               // seconds between the pictures the network knows
constexpr float kHonest = 1.4f;                // measured: its errors are this much larger than it says
constexpr float kNoLine = 1.0f, kNoEdge = 1.2f;            // with more uncertainty nothing is given [m]
constexpr float kFirst = 4.0f, kLast = 80.0f, kEvery = 2.0f;                  // points of an edge [m]
constexpr float kMoving = 5.0f;                // below that the direction of movement says little [m/s]

float chance(float logit) { return 1 / (1 + std::exp(-std::min(std::max(logit, -20.0f), 20.0f))); }
float deviation(float logarithm) { return kHonest * std::exp(std::min(logarithm, 11.0f)); }

/// A line across the road as the network gives it.
struct Course {
    const float *mean, *spread;                // every second number is y
    float scale;
    float x(int i) const { return scale * stepAt(i); }
    float y(int i) const { return scale * mean[2 * i]; }
    float sigma(int i) const { return scale * deviation(spread[2 * i]); }
    /// y and sigma after `at` metres, a straight line between the two nearest steps.
    std::pair<float, float> between(float at) const {
        int i = 0;
        while (i < kSteps - 2 && x(i + 1) < at) ++i;
        const float f = std::min(std::max((at - x(i)) / (x(i + 1) - x(i)), 0.0f), 1.0f);
        return {y(i) + f * (y(i + 1) - y(i)), sigma(i) + f * (sigma(i + 1) - sigma(i))};
    }
    /// Up to here the uncertainty stays below `limit`.
    float reach(float limit) const {
        int i = 0;
        while (i < kSteps && std::isfinite(y(i)) && sigma(i) <= limit) ++i;
        return i > 0 ? x(i - 1) : 0;
    }
};

/// Cubic through the course, certain places count more.
bool cubic(const Course& course, float end, LaneLine& line) {
    constexpr double kUnit = 50;               // keeps the equations well-behaved
    double a[4][5] = {};
    int used = 0;
    for (int i = 0; i < kSteps && course.x(i) <= end + 1e-3f; ++i, ++used) {
        const double x = course.x(i) / kUnit, s = std::max(course.sigma(i), 0.03f), w = 1 / (s * s);
        const double p[4] = {1, x, x * x, x * x * x};
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) a[r][c] += w * p[r] * p[c];
            a[r][4] += w * p[r] * course.y(i);
        }
    }
    if (used < 6) return false;
    for (int k = 0; k < 4; ++k) {              // positive definite: no exchange of rows needed
        if (std::fabs(a[k][k]) < 1e-12) return false;
        for (int r = 0; r < 4; ++r) {
            if (r == k) continue;
            const double f = a[r][k] / a[k][k];
            for (int c = k; c < 5; ++c) a[r][c] -= f * a[k][c];
        }
    }
    line.c0 = static_cast<float>(a[0][4] / a[0][0]);
    line.c1 = static_cast<float>(a[1][4] / a[1][1] / kUnit);
    line.c2 = static_cast<float>(a[2][4] / a[2][2] / (kUnit * kUnit));
    line.c3 = static_cast<float>(a[3][4] / a[3][3] / (kUnit * kUnit * kUnit));
    return true;
}

void readLanes(const Raw& raw, float scale, RoadLook& out) {
    LaneLine* const lines[4] = {&out.lanes.left2, &out.lanes.left, &out.lanes.right, &out.lanes.right2};
    for (int k = 0; k < 4; ++k) {
        const Course course{raw.lanes + k * kSteps * 2, raw.lanes + (4 + k) * kSteps * 2, scale};
        LaneLine line;
        line.x_end = course.reach(kNoLine);
        if (!cubic(course, line.x_end, line)) continue;
        line.confidence = chance(raw.lane_chances[2 * k + 1]);
        *lines[k] = line;
        out.lane_sigma[static_cast<size_t>(k)] = course.between(20).second;
    }
    LaneState& l = out.lanes;
    l.valid = l.left.confidence > 0.5f && l.right.confidence > 0.5f;
    if (!l.valid) return;
    const float width = l.right.at(8) - l.left.at(8);
    l.valid = width > 2 && width < 6;
    if (!l.valid) return;
    l.width = width;
    l.curvature = l.left.c2 + l.right.c2 + 20 * 3 * (l.left.c3 + l.right.c3);       // middle of both, 20 m ahead
}

void readEdge(const Course& course, RoadEdge& edge) {
    const float end = std::min(course.reach(kNoEdge), kLast);
    float sum = 0;
    for (float x = kFirst; x <= end; x += kEvery) {
        const auto p = course.between(x);
        edge.points.push_back({x, p.first, p.second});
        if (x <= 20) sum += 1 - p.second / kNoEdge;
    }
    if (edge.points.size() < 2) { edge.points.clear(); return; }
    edge.open.assign(edge.points.size(), 0);
    edge.confidence = std::min(std::max(sum / ((20 - kFirst) / kEvery + 1), 0.0f), 1.0f);
}

} // namespace

float stepAt(int i) { return 192.0f * static_cast<float>(i * i) / static_cast<float>((kSteps - 1) * (kSteps - 1)); }

float assumedHeight(const Raw& raw) { return raw.ground[2]; }

void read(const Raw& raw, float height, float apart, RoadLook& out) {
    // Measured with lenses at 1.15 to 1.75 m: lines follow the height, edges too but the network sets them a little too far
    // outside, and half of what it knows about the distance of a vehicle is the size of the vehicle.
    const float lines = height / kUsualHeight, edges = height, vehicle = std::sqrt(lines);
    out.lanes = {};
    out.lane_sigma.fill(kInf);
    out.left = out.right = {};
    out.height = height;
    readLanes(raw, lines, out);
    readEdge({raw.edges, raw.edges + 2 * kSteps * 2, edges}, out.left);
    readEdge({raw.edges + kSteps * 2, raw.edges + 3 * kSteps * 2, edges}, out.right);

    const float speeds = vehicle * kTrained / apart;             // the network does not know how much time went by
    const float* lead = raw.leads;
    const float* spread = raw.leads + 3 * 6 * 4;
    out.lead.probability = chance(raw.lead_chances[0]);
    out.lead.x = vehicle * lead[0];
    out.lead.y = vehicle * lead[1];
    out.lead.vx = speeds * (lead[2] - raw.motion[0]);
    out.lead.accel = speeds * lead[3];
    out.lead.sigma_x = vehicle * deviation(spread[0]);
    out.lead.sigma_y = vehicle * deviation(spread[1]);
    out.lead.sigma_vx = speeds * deviation(spread[2]);

    out.motion.speed = speeds * raw.motion[0];
    out.motion.speed_sigma = speeds * deviation(raw.motion[6]);
    out.motion.yaw_rate = raw.motion[5] * kTrained / apart;
    const bool moving = out.motion.speed > kMoving;
    out.motion.yaw = moving ? -std::atan2(raw.motion[1], raw.motion[0]) : 0;
    out.motion.pitch = moving ? std::atan2(-raw.motion[2], raw.motion[0]) : 0;
}

} // namespace road_net
} // namespace miles
