#include "lanes_marks.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace lanes {
namespace {

constexpr float kNearest   = 3.5f;     // m, closer rows show the bonnet
constexpr float kFarthest  = 60.0f;    // m
constexpr float kReach     = 8.0f;     // m to each side
constexpr float kNominal   = 0.15f;    // m, usual stripe width
constexpr float kMinWidth  = 0.06f, kMaxWidth = 0.38f;
constexpr float kMinStep   = 3.0f;     // gray levels
constexpr float kLength    = 1.0f;     // m, shorter stripes count less

float square(float v) { return v * v; }

} // namespace

CameraAxes::CameraAxes(const CameraPose& pose, float pitch_offset) {
    const float cy = std::cos(pose.yaw), sy = std::sin(pose.yaw);
    const float cp = std::cos(pose.pitch + pitch_offset), sp = std::sin(pose.pitch + pitch_offset);
    const float cr = std::cos(pose.roll), sr = std::sin(pose.roll);
    const float r[3][3] = {{cy * cp, -sy * cr - cy * sp * sr, sy * sr - cy * sp * cr},
                           {sy * cp,  cy * cr - sy * sp * sr, -cy * sr - sy * sp * cr},
                           {sp, cp * sr, cp * cr}};
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) m[i][j] = r[i][j];
}

Vec3 CameraAxes::toRoad(float p, float q) const {
    return {m[0][0] + m[0][1] * p + m[0][2] * q,
            m[1][0] + m[1][1] * p + m[1][2] * q,
            m[2][0] + m[2][1] * p + m[2][2] * q};
}

bool CameraAxes::toCamera(const Vec3& road, float& p, float& q) const {
    const float x = m[0][0] * road.x + m[1][0] * road.y + m[2][0] * road.z;
    if (x < 1e-4f) return false;
    p = (m[0][1] * road.x + m[1][1] * road.y + m[2][1] * road.z) / x;
    q = (m[0][2] * road.x + m[1][2] * road.y + m[2][2] * road.z) / x;
    return true;
}

void aimAt(float p, float q, float roll, float& pitch, float& yaw) {
    const float cr = std::cos(roll), sr = std::sin(roll);
    pitch = -std::atan(sr * p + cr * q);
    yaw   = -std::atan((cr * p - sr * q) * std::cos(pitch));
}

void MarkScanner::scan(const Image& image, const CameraAxes& axes, float height, float slack) {
    marks_.clear(); segments_.clear(); rows_.clear();
    chains_.clear(); open_.clear();
    const Intrinsics& cam = image.cam;
    const int w = cam.width, h = cam.height;
    if (w < 32 || h < 32 || cam.fx <= 0 || cam.fy <= 0 || height <= 0 ||
        image.gray.size() < static_cast<size_t>(w) * static_cast<size_t>(h)) return;

    sum_.resize(static_cast<size_t>(w) + 1);
    edge_.resize(static_cast<size_t>(w) + 1);
    const int step = std::max(1, static_cast<int>(std::lround(cam.fy / 900.0f)));

    int row = 0;
    for (int v = h - 1; v >= 0; v -= step, ++row) {
        const float q = (static_cast<float>(v) - cam.cy) / cam.fy;
        // Direction of this row at the middle of the road: walk along the row to a = 0.
        const Vec3 left = axes.toRoad(0, q), delta = {axes.m[0][1], axes.m[1][1], axes.m[2][1]};
        const float p_mid = -left.y / delta.y;
        const Vec3 mid = axes.toRoad(p_mid, q);
        const float theta = mid.z / mid.x;
        if (theta > height / kNearest + slack) continue;
        if (theta + slack < height / kFarthest) break;

        const float theta_low = std::max(theta - slack, height / kFarthest), theta_high = theta + slack;
        const float reach = kReach * theta_high / height;
        const float focal = cam.fx;
        const float per_metre = focal * std::max(theta, height / kFarthest) / height;   // pixels
        const int   s  = std::clamp(static_cast<int>(std::lround(0.4f * kNominal * per_metre)), 1, 14);
        const float w_min = std::max(1.2f, kMinWidth * focal * theta_low / height);
        const float w_max = kMaxWidth * focal * theta_high / height + 1.5f;
        const int   u0 = std::clamp(static_cast<int>(cam.cx + focal * (p_mid - reach)), 0, w);
        const int   u1 = std::clamp(static_cast<int>(cam.cx + focal * (p_mid + reach)), 0, w);
        const int   n  = u1 - u0;
        if (n < 4 * s + 8) continue;

        const uint8_t* gray = image.gray.data() + static_cast<size_t>(v) * static_cast<size_t>(w) + u0;
        int* sum = sum_.data();
        int* edge = edge_.data();
        int total = 0;
        sum[0] = 0;
        for (int i = 0; i < n; ++i) { total += gray[i]; sum[i + 1] = total; }
        // edge[i]: brightness right of position i minus left of it, times s.
        int activity = 0;
        for (int i = s; i <= n - s; ++i) {
            edge[i] = sum[i + s] - 2 * sum[i] + sum[i - s];
            activity += std::abs(edge[i]);
        }
        const float mean_edge = static_cast<float>(activity) / static_cast<float>(n - 2 * s + 1);
        const int threshold = static_cast<int>(std::max(kMinStep * static_cast<float>(s), 2.2f * mean_edge));

        Row info;
        info.theta = theta;
        const Vec3 r0 = axes.toRoad((static_cast<float>(u0 + s) - cam.cx) / focal, q);
        const Vec3 r1 = axes.toRoad((static_cast<float>(u1 - s) - cam.cx) / focal, q);
        info.a_min = r0.y / r0.x;
        info.a_max = r1.y / r1.x;
        rows_.push_back(info);
        const int row_index = static_cast<int>(rows_.size()) - 1;

        const size_t open_before = open_.size();
        int rise = -1;
        for (int i = s + 1; i < n - s; ++i) {
            const int e = edge[i];
            if (e >= threshold) {
                if (e > edge[i - 1] && e >= edge[i + 1] &&
                    (rise < 0 || e * 10 >= edge[rise] * 7 || static_cast<float>(i - rise) > w_max)) rise = i;
                continue;
            }
            if (-e < threshold || rise < 0 || !(e < edge[i - 1] && e <= edge[i + 1])) continue;
            const int up = edge[rise], down = -e;
            const auto refined = [edge](int k) {
                const float a = static_cast<float>(edge[k - 1]), b = static_cast<float>(edge[k]), c = static_cast<float>(edge[k + 1]);
                const float curve = a - 2 * b + c;
                return static_cast<float>(k) + (std::fabs(curve) > 1e-3f ? 0.5f * (a - c) / curve : 0.0f);
            };
            const float from = refined(rise), to = refined(i), width = to - from;
            if (width > w_max) { rise = -1; continue; }
            if (width < w_min || down * 5 < up * 2 || up * 5 < down * 2) continue;
            rise = -1;

            const float u = static_cast<float>(u0) + 0.5f * (from + to) - 0.5f;
            const float p = (u - cam.cx) / focal;
            const Vec3  ray = axes.toRoad(p, q);
            Mark mark;
            mark.a = ray.y / ray.x;
            mark.theta = ray.z / ray.x;
            mark.row = row_index;

            // Continue a stripe from the rows below, or start a new one.
            int best = -1;
            float best_gap = 1e9f;
            for (size_t k = 0; k < open_before; ++k) {
                const Chain& c = chains_[static_cast<size_t>(open_[k])];
                const float dq = q - c.q_last;
                float expected, tolerance;
                if (c.n >= 5) {
                    const double det = c.n * c.sqq - c.sq * c.sq;
                    const double b = det > 0 ? (c.n * c.sqp - c.sq * c.sp) / det : 0;
                    const double a0 = (c.sp - b * c.sq) / c.n;
                    expected = static_cast<float>(a0 + b * (q - c.q0)) + c.p0;
                    tolerance = 1.5f + 0.15f * width;
                } else {
                    // Lines run towards the point straight ahead.
                    expected = c.p_last + (c.p_last - p_mid) / std::max(theta, 0.02f) * dq;
                    tolerance = 2.0f + 0.2f * width + 30.0f * slack * std::fabs(static_cast<float>(row - c.row_last));
                }
                const float gap = std::fabs(expected - p) * focal;
                if (gap > tolerance || gap >= best_gap) continue;
                if (width > 1.8f * c.width + 1.5f || c.width > 1.8f * width + 1.5f) continue;
                best = open_[k];
                best_gap = gap;
            }
            if (best < 0) {
                best = static_cast<int>(chains_.size());
                chains_.push_back({0, 0, 0, 0, 0, 0, q, p, p, q, width, row});
                open_.push_back(best);
            }
            Chain& c = chains_[static_cast<size_t>(best)];
            const double dq = q - c.q0, dp = p - c.p0;
            c.n += 1; c.sq += dq; c.sp += dp; c.sqq += dq * dq; c.sqp += dq * dp; c.spp += dp * dp;
            c.p_last = p; c.q_last = q; c.row_last = row;
            c.width = 0.7f * c.width + 0.3f * width;
            mark.chain = best;
            marks_.push_back(mark);
        }
        open_.erase(std::remove_if(open_.begin(), open_.end(), [&](int k) {
            return row - chains_[static_cast<size_t>(k)].row_last >= 3; }), open_.end());
    }

    std::vector<Mark>& course = course_;           // slope of every chain in road axes
    course.assign(chains_.size(), Mark());
    for (size_t i = 0; i < chains_.size(); ++i) {
        const Chain& c = chains_[i];
        // A stripe is judged by its length on the road: near the car many rows are needed.
        const Vec3 first = axes.toRoad(c.p0, c.q0), last = axes.toRoad(c.p_last, c.q_last);
        const float nearest = std::max(first.z / first.x, height / kFarthest), farthest = std::max(last.z / last.x, height / kFarthest);
        const float metres = height / farthest - height / nearest;
        course[i].weight = std::min(1.0f, 0.1f + 0.9f * metres / kLength);
        if (c.n < 4) continue;
        const double det = c.n * c.sqq - c.sq * c.sq;
        if (det <= 0) continue;
        const double b = (c.n * c.sqp - c.sq * c.sp) / det, a0 = (c.sp - b * c.sq) / c.n;
        const double rest = std::max(0.0, c.spp - a0 * c.sp - b * c.sqp) / c.n;
        const double pixel = 1.0 / cam.fx;
        Segment s;
        s.q_near = c.q0;
        s.q_far = c.q_last;
        s.p_near = static_cast<float>(c.p0 + a0);
        s.slope = static_cast<float>(b);
        // Neighbouring rows are not independent: count every fourth.
        s.sigma_slope = static_cast<float>(std::sqrt((rest + 0.25 * pixel * pixel) * 4 * c.n / det));
        const Vec3 near = axes.toRoad(s.p_near, s.q_near);
        const Vec3 far = axes.toRoad(s.p_near + s.slope * (s.q_far - s.q_near), s.q_far);
        course[i].slope = (near.y / near.x - far.y / far.x) / (near.z / near.x - far.z / far.x);
        course[i].slope_sigma = s.sigma_slope;
        // Chance chains in a noisy picture jump from row to row.
        const double straight = square(0.1f * c.width) + 0.5;                // pixels squared
        if (c.n >= 6 && metres > kLength && rest < straight * pixel * pixel) segments_.push_back(s);
    }
    for (Mark& m : marks_) {
        const Mark& c = course[static_cast<size_t>(m.chain)];
        m.weight = c.weight;
        m.slope = c.slope;
        m.slope_sigma = c.slope_sigma;
    }
}

} // namespace lanes
} // namespace miles
