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

namespace {

// Unknowns of one pair of pictures: the four errors of the pose, then the nose-dive and the turn between
// the two pictures that the sensors did not see.
constexpr int    kAll = UNKNOWNS + 2, DIVE = UNKNOWNS, TURN = UNKNOWNS + 1;
constexpr size_t kAlone = 5;                  // patches in one pair of pictures that can be judged alone
constexpr size_t kTogether = 12;              // patches of several pairs
constexpr size_t kWait = 25;                  // pairs, two or three seconds
constexpr float  kClear = 0.85f;              // correlation: with few neighbours a patch has to be sure of itself
constexpr double kAgree = 0.6;                // share of the patches; by chance it is about a third
constexpr double kDive = 0.0035, kTurn = 0.0015;      // rad, one standard deviation

/// One patch: how its shift follows from the unknowns.
struct Rule {
    double jx[kAll], jy[kAll], sx, sy;

    Rule(const GroundShift& s, double h) {
        const double d = s.way, far = s.x + d;
        const double x[kAll] = {d * (2 * s.x + d) / h, 0, d * s.y / h, -d, far * far / h, 0};
        const double y[kAll] = {d * s.y / h, -d, 0, 0, far * s.y / h, s.x + 0.5 * d};
        std::copy(x, x + kAll, jx);
        std::copy(y, y + kAll, jy);
        const double vague = 0.0012 * (1 - s.match);
        sx = std::sqrt(square(0.04) + square(0.004 * far) + vague / std::max(s.sharp_x, 0.002f));
        sy = std::sqrt(square(0.02) + square(0.002 * far) + vague / std::max(s.sharp_y, 0.002f));
    }
};

} // namespace

/// Finds the pose for which the patches of all pairs moved as the car did. With `search` the start may be far off and
/// many patches may be wrong. False if too few agree.
bool GroundSum::fit(std::vector<Pair>& pairs, const Estimate& now, bool search, Belief& out) {
    double state[UNKNOWNS], prior[UNKNOWNS];
    for (int i = 0; i < UNKNOWNS; ++i) {
        state[i] = pairs[0].at[i];
        prior[i] = 1 / square(std::max(now.sigma[i], 0.002));
    }
    double patches = 0;
    for (const Pair& p : pairs) patches += static_cast<double>(p.shifts.size());

    // Patches that agree without help from dives; the dives are part of their noise.
    const auto agree = [&](double pitch, double size, double& cost) {
        double fitting = 0;
        cost = 0;
        for (const Pair& p : pairs) for (const GroundShift& s : p.shifts) {
            const Rule r(s, std::exp(p.at[SIZE]));
            const double dx = s.dx - r.jx[PITCH] * (pitch - p.at[PITCH]) - r.jx[SIZE] * (size - p.at[SIZE]);
            const double e = square(dx) / (square(r.sx) + square(0.5 * kDive * r.jx[DIVE]));
            cost += std::min(e, 4.0);
            fitting += e < 4;
        }
        return fitting;
    };
    if (search) {
        constexpr int kSizes = 12, kPitches = 2;
        double best = 1e18;
        for (int i = -kSizes; i <= kSizes; ++i) for (int j = -kPitches; j <= kPitches; ++j) {
            const double size = now.mean[SIZE] + 0.02 * i, pitch = now.mean[PITCH] + 0.6 * j * std::min(now.sigma[PITCH], 0.5 * kDegree);
            double cost;
            agree(pitch, size, cost);
            cost += prior[SIZE] * square(size - now.mean[SIZE]) + prior[PITCH] * square(pitch - now.mean[PITCH]);
            if (cost < best) { best = cost; state[SIZE] = size; state[PITCH] = pitch; }
        }
    }

    double info[UNKNOWNS][UNKNOWNS], value[UNKNOWNS], fitting = 0;
    struct Hidden { double x[2] = {}, a[2][kAll] = {}, b[2] = {}; };      // Dive and turn of a pair, and how they follow from the pose
    std::vector<Hidden> hidden(pairs.size());
    const double extra[kAll] = {0, 0, 0, 0, 1 / square(kDive), 1 / square(kTurn)};
    constexpr int kRounds = 6;
    for (int round = 0; round < kRounds; ++round) {
        const double scale = round < 2 && !search ? 3 : 1;
        for (int i = 0; i < UNKNOWNS; ++i) { value[i] = 0; for (int j = 0; j < UNKNOWNS; ++j) info[i][j] = 0; }
        fitting = 0;
        for (size_t k = 0; k < pairs.size(); ++k) {
            const Pair& p = pairs[k];
            Hidden& own = hidden[k];
            double a[kAll][kAll] = {}, b[kAll] = {}, x[kAll];
            for (int i = 0; i < UNKNOWNS; ++i) x[i] = state[i] - p.at[i];
            for (int i = UNKNOWNS; i < kAll; ++i) x[i] = own.x[i - UNKNOWNS];
            for (const GroundShift& s : p.shifts) {
                const Rule r(s, std::exp(p.at[SIZE]));
                double rx = s.dx, ry = s.dy;
                for (int i = 0; i < kAll; ++i) { rx -= r.jx[i] * x[i]; ry -= r.jy[i] * x[i]; }
                const double w = 1 / (1 + (square(rx / r.sx) + square(ry / r.sy)) / square(1.5 * scale));
                fitting += w;
                const double wx = w * w / square(r.sx), wy = w * w / square(r.sy);
                for (int i = 0; i < kAll; ++i) {
                    b[i] += wx * r.jx[i] * s.dx + wy * r.jy[i] * s.dy;
                    for (int j = 0; j < kAll; ++j) a[i][j] += wx * r.jx[i] * r.jx[j] + wy * r.jy[i] * r.jy[j];
                }
            }
            // Take out dive and turn, which are only known within limits.
            for (int i : {TURN, DIVE}) {
                a[i][i] += extra[i];
                std::copy(a[i], a[i] + kAll, own.a[i - UNKNOWNS]);
                own.b[i - UNKNOWNS] = b[i];
                for (int j = 0; j < i; ++j) {
                    const double f = a[j][i] / a[i][i];
                    b[j] -= f * b[i];
                    for (int l = 0; l < i; ++l) a[j][l] -= f * a[i][l];
                }
            }
            // From errors to absolute angles.
            for (int i = 0; i < UNKNOWNS; ++i) {
                value[i] += b[i];
                for (int j = 0; j < UNKNOWNS; ++j) { info[i][j] += a[i][j]; value[i] += a[i][j] * p.at[j]; }
            }
        }
        double a[UNKNOWNS][UNKNOWNS], c[UNKNOWNS][UNKNOWNS], b[UNKNOWNS];
        for (int i = 0; i < UNKNOWNS; ++i) {
            b[i] = value[i] + prior[i] * now.mean[i];
            for (int j = 0; j < UNKNOWNS; ++j) a[i][j] = info[i][j] + (i == j ? prior[i] : 0);
        }
        if (!invert(a, c)) return false;
        for (int i = 0; i < UNKNOWNS; ++i) { state[i] = 0; for (int j = 0; j < UNKNOWNS; ++j) state[i] += c[i][j] * b[j]; }
        for (size_t k = 0; k < pairs.size(); ++k) for (int i : {DIVE, TURN}) {
            Hidden& own = hidden[k];
            const double* line = own.a[i - UNKNOWNS];
            double left = own.b[i - UNKNOWNS];
            for (int j = 0; j < i; ++j) left -= line[j] * (j < UNKNOWNS ? state[j] - pairs[k].at[j] : own.x[j - UNKNOWNS]);
            own.x[i - UNKNOWNS] = left / line[i];
        }
    }
    if (search) {
        double cost;
        if (agree(state[PITCH], state[SIZE], cost) < kAgree * patches) return false;
    }
    if (fitting < 4 || fitting < 0.35 * patches) return false;
    for (int i = 0; i < UNKNOWNS; ++i) {
        out.value[i] = value[i];
        for (int j = 0; j < UNKNOWNS; ++j) out.info[i][j] = info[i][j];
    }
    return true;
}

bool GroundSum::add(const std::vector<GroundShift>& shifts, const CameraPose& pose, const Estimate& now) {
    if (shifts.empty()) return false;
    std::vector<Pair> pair(1);
    const double at[UNKNOWNS] = {pose.pitch, pose.yaw, pose.roll, std::log(pose.height)};
    std::copy(at, at + UNKNOWNS, pair[0].at);
    pair[0].shifts = shifts;
    if (shifts.size() < kAlone) return gather(pair[0], now);
    Belief b;
    if (!fit(pair, now, false, b)) return gather(pair[0], now);
    sum_.add(b);
    ++pairs_;
    return true;
}

/// On a dark or smooth road every picture shows only a few patches, some of them wrong. Those of a second or two tell together
/// which ones move with the road.
bool GroundSum::gather(Pair& pair, const Estimate& now) {
    auto& s = pair.shifts;
    s.erase(std::remove_if(s.begin(), s.end(), [](const GroundShift& g) { return g.match < kClear; }), s.end());
    if (s.empty()) return false;
    if (few_.size() >= kWait) { if (agreed_) settle(); else few_.erase(few_.begin()); }
    few_.push_back(pair);
    size_t patches = 0;
    for (const Pair& p : few_) patches += p.shifts.size();
    agreed_ = few_.size() >= 4 && patches >= kTogether && fit(few_, now, true, together_);
    return agreed_;
}

/// What the few said together counts from now on like the others.
void GroundSum::settle() {
    sum_.add(together_);
    pairs_ = pairs();
    few_.clear();
    agreed_ = false;
}

void GroundSum::next() {
    if (agreed_) few_.clear();
    agreed_ = false;
    sum_ = Belief();
    pairs_ = 0;
}

bool GroundSum::belief(Belief& out) const {
    if (pairs_ < 3 && !agreed_) return false;
    Belief all = sum_;
    if (agreed_) all.add(together_);
    // The road is not perfectly flat and errors repeat from picture to picture:
    // one second never tells more than this.
    const double limit[UNKNOWNS] = {0.4 * kDegree, 0.3 * kDegree, 0.8 * kDegree, 0.05};
    double a[UNKNOWNS][UNKNOWNS], c[UNKNOWNS][UNKNOWNS];
    for (int i = 0; i < UNKNOWNS; ++i) for (int j = 0; j < UNKNOWNS; ++j) a[i][j] = all.info[i][j] + (i == j ? 1.0 : 0);
    if (!invert(a, c)) return false;
    double mean[UNKNOWNS] = {};
    for (int i = 0; i < UNKNOWNS; ++i) for (int j = 0; j < UNKNOWNS; ++j) mean[i] += c[i][j] * all.value[j];
    for (int i = 0; i < UNKNOWNS; ++i) c[i][i] += square(limit[i]);
    if (!invert(c, a)) return false;
    out = Belief();
    for (int i = 0; i < UNKNOWNS; ++i) for (int j = 0; j < UNKNOWNS; ++j) { out.info[i][j] = a[i][j]; out.value[i] += a[i][j] * mean[j]; }
    return true;
}

} // namespace calib
} // namespace miles
