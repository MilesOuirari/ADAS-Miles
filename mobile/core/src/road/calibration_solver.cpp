#include "calibration_solver.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace calib {
namespace {

constexpr double kDegree = 3.14159265358979323846 / 180;
double square(double v) { return v * v; }

/// Inverse of a small symmetric positive matrix by Gauss-Jordan; false if singular.
template <int N>
bool invert(const double (&in)[N][N], double (&out)[N][N]) {
    double a[N][N];
    for (int i = 0; i < N; ++i) for (int j = 0; j < N; ++j) { a[i][j] = in[i][j]; out[i][j] = i == j; }
    for (int c = 0; c < N; ++c) {
        int p = c;
        for (int r = c + 1; r < N; ++r) if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (!(std::fabs(a[p][c]) > 1e-12)) return false;
        for (int k = 0; k < N; ++k) { std::swap(a[p][k], a[c][k]); std::swap(out[p][k], out[c][k]); }
        const double d = 1 / a[c][c];
        for (int k = 0; k < N; ++k) { a[c][k] *= d; out[c][k] *= d; }
        for (int r = 0; r < N; ++r) if (r != c) {
            const double f = a[r][c];
            for (int k = 0; k < N; ++k) { a[r][k] -= f * a[c][k]; out[r][k] -= f * out[c][k]; }
        }
    }
    return true;
}

} // namespace

void Belief::add(int k, double mean, double sigma) {
    const double w = 1 / (sigma * sigma);
    info[k][k] += w;
    value[k] += w * mean;
}

void Belief::add(const Belief& other, double weight) {
    for (int i = 0; i < UNKNOWNS; ++i) {
        value[i] += weight * other.value[i];
        for (int j = 0; j < UNKNOWNS; ++j) info[i][j] += weight * other.info[i][j];
    }
}

bool Belief::empty() const {
    for (int i = 0; i < UNKNOWNS; ++i) if (info[i][i] > 0) return false;
    return true;
}

bool Belief::single(int k, double& mean, double& sigma) const {
    Belief b = *this;
    const double weak[UNKNOWNS] = {0.3, 0.3, 0.1, 0.3};
    for (int i = 0; i < UNKNOWNS; ++i) b.info[i][i] += 1 / square(weak[i]);
    b.value[SIZE] += std::log(1.25) / square(weak[SIZE]);
    double c[UNKNOWNS][UNKNOWNS];
    if (!invert(b.info, c)) return false;
    mean = 0;
    for (int j = 0; j < UNKNOWNS; ++j) mean += c[k][j] * b.value[j];
    sigma = std::sqrt(c[k][k]);
    return sigma < 0.9 * weak[k];
}

Estimate combine(const Belief& start, const std::vector<Belief>& beliefs) {
    Estimate e;
    std::vector<double> weight(beliefs.size(), 1.0);
    double c[UNKNOWNS][UNKNOWNS] = {};
    for (int round = 0; round < 8; ++round) {
        Belief sum = start;
        for (size_t i = 0; i < beliefs.size(); ++i) sum.add(beliefs[i], weight[i]);
        if (!invert(sum.info, c)) return e;
        for (int i = 0; i < UNKNOWNS; ++i) {
            e.mean[i] = 0;
            for (int j = 0; j < UNKNOWNS; ++j) e.mean[i] += c[i][j] * sum.value[j];
        }
        double total = 0, count = 0;
        for (size_t i = 0; i < beliefs.size(); ++i) {
            // Squared distance between this observation alone and the common estimate.
            const Belief& b = beliefs[i];
            double own[UNKNOWNS][UNKNOWNS], loose[UNKNOWNS][UNKNOWNS], miss[UNKNOWNS];
            for (int p = 0; p < UNKNOWNS; ++p) for (int q = 0; q < UNKNOWNS; ++q) loose[p][q] = b.info[p][q] + (p == q ? 1e-3 : 0);
            if (!invert(loose, own)) { weight[i] = 0; continue; }
            for (int p = 0; p < UNKNOWNS; ++p) {
                miss[p] = b.value[p];
                for (int q = 0; q < UNKNOWNS; ++q) miss[p] -= b.info[p][q] * e.mean[q];
            }
            double d = 0;
            for (int p = 0; p < UNKNOWNS; ++p) for (int q = 0; q < UNKNOWNS; ++q) d += miss[p] * own[p][q] * miss[q];
            weight[i] = 1 / (1 + std::max(0.0, d) / 6);
            total += weight[i] * d;
            count += weight[i];
        }
        e.spread = count > 0 ? std::max(1.0, total / (3 * count)) : 1;
    }
    for (int i = 0; i < UNKNOWNS; ++i) e.sigma[i] = std::sqrt(c[i][i] * e.spread);
    return e;
}

bool GroundSum::add(const std::vector<GroundShift>& shifts, const CameraPose& pose, const Estimate& now) {
    if (shifts.size() < 5) return false;
    // Unknowns: the four errors of the pose, then the nose-dive and the turn between
    // the two pictures that the sensors did not see.
    constexpr int N = UNKNOWNS + 2, DIVE = UNKNOWNS, TURN = UNKNOWNS + 1;
    const double h = pose.height;
    double state[N] = {}, info[N][N], value[N];
    double fitting = 0;
    double prior[N];
    for (int i = 0; i < UNKNOWNS; ++i) prior[i] = 1 / square(std::max(now.sigma[i], 0.002));
    prior[DIVE] = 1 / square(0.0035);
    prior[TURN] = 1 / square(0.0015);
    for (int round = 0; round < 6; ++round) {
        const double scale = round < 2 ? 3 : 1;
        for (int i = 0; i < N; ++i) { value[i] = 0; for (int j = 0; j < N; ++j) info[i][j] = 0; }
        fitting = 0;
        for (const GroundShift& s : shifts) {
            const double d = s.way, far = s.x + d;
            const double jx[N] = {d * (2 * s.x + d) / h, 0, d * s.y / h, -d, far * far / h, 0};
            const double jy[N] = {d * s.y / h, -d, 0, 0, far * s.y / h, s.x + 0.5 * d};
            const double sx = std::sqrt(square(0.04) + square(0.004 * far) + 0.0012 * (1 - s.match) / std::max(s.sharp_x, 0.002f));
            const double sy = std::sqrt(square(0.02) + square(0.002 * far) + 0.0012 * (1 - s.match) / std::max(s.sharp_y, 0.002f));
            double rx = s.dx, ry = s.dy;
            for (int i = 0; i < N; ++i) { rx -= jx[i] * state[i]; ry -= jy[i] * state[i]; }
            const double w = 1 / (1 + (square(rx / sx) + square(ry / sy)) / square(1.5 * scale));
            fitting += w;
            const double wx = w * w / (sx * sx), wy = w * w / (sy * sy);
            for (int i = 0; i < N; ++i) {
                value[i] += wx * jx[i] * s.dx + wy * jy[i] * s.dy;
                for (int j = 0; j < N; ++j) info[i][j] += wx * jx[i] * jx[j] + wy * jy[i] * jy[j];
            }
        }
        double a[N][N], c[N][N];
        for (int i = 0; i < N; ++i) for (int j = 0; j < N; ++j) a[i][j] = info[i][j] + (i == j ? prior[i] : 0);
        if (!invert(a, c)) return false;
        for (int i = 0; i < N; ++i) { state[i] = 0; for (int j = 0; j < N; ++j) state[i] += c[i][j] * value[j]; }
    }
    if (fitting < 4 || fitting < 0.35 * static_cast<double>(shifts.size())) return false;

    // Remove dive and turn, which are only known within limits.
    info[DIVE][DIVE] += prior[DIVE];
    info[TURN][TURN] += prior[TURN];
    for (int k : {TURN, DIVE}) {
        for (int i = 0; i < k; ++i) {
            const double f = info[i][k] / info[k][k];
            value[i] -= f * value[k];
            for (int j = 0; j < k; ++j) info[i][j] -= f * info[k][j];
        }
    }
    // From errors to absolute angles.
    const double at[UNKNOWNS] = {pose.pitch, pose.yaw, pose.roll, std::log(h)};
    Belief b;
    for (int i = 0; i < UNKNOWNS; ++i) {
        b.value[i] = value[i];
        for (int j = 0; j < UNKNOWNS; ++j) { b.info[i][j] = info[i][j]; b.value[i] += info[i][j] * at[j]; }
    }
    sum_.add(b);
    ++pairs_;
    return true;
}

bool GroundSum::belief(Belief& out) const {
    if (pairs_ < 3) return false;
    // The road is not perfectly flat and errors repeat from picture to picture:
    // one second never tells more than this.
    const double limit[UNKNOWNS] = {0.4 * kDegree, 0.3 * kDegree, 0.8 * kDegree, 0.05};
    double a[UNKNOWNS][UNKNOWNS], c[UNKNOWNS][UNKNOWNS];
    for (int i = 0; i < UNKNOWNS; ++i) for (int j = 0; j < UNKNOWNS; ++j) a[i][j] = sum_.info[i][j] + (i == j ? 1.0 : 0);
    if (!invert(a, c)) return false;
    double mean[UNKNOWNS] = {};
    for (int i = 0; i < UNKNOWNS; ++i) for (int j = 0; j < UNKNOWNS; ++j) mean[i] += c[i][j] * sum_.value[j];
    for (int i = 0; i < UNKNOWNS; ++i) c[i][i] += square(limit[i]);
    if (!invert(c, a)) return false;
    out = Belief();
    for (int i = 0; i < UNKNOWNS; ++i) for (int j = 0; j < UNKNOWNS; ++j) { out.info[i][j] = a[i][j]; out.value[i] += a[i][j] * mean[j]; }
    return true;
}

} // namespace calib
} // namespace miles
