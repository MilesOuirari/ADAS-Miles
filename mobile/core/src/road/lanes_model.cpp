#include "lanes_model.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace lanes {
namespace {

constexpr float kBin = 0.1f;                       // m, histogram over the lateral position
constexpr int   kBins = 144;                       // +-7.2 m
constexpr float kSide = kBin * kBins / 2;
constexpr int   kNarrow = 27, kWide = 39;           // bins, usual lane widths
constexpr float kFar = 45.0f, kJudge = 35.0f, kNear = 15.0f;   // m
constexpr float kMinTheta = 0.012f;

double square(double v) { return v * v; }

/// 1 when the direction of a stripe fits a line that runs `side` metres beside the car.
float agreement(float slope, float sigma, float side, float bend, float d, float height) {
    const float expected = (side - bend * d * d) / height, tolerance = 0.12f + sigma;
    const float miss = (slope - expected) / tolerance;
    return 1 / (1 + miss * miss);
}

/// 0..1, small for shapes that hardly occur: aslant to the driving direction, strongly tilted,
/// bent much more than the path driven just now.
float likelihood(const Shape& s, const Course& course) {
    const float aside = s.heading / (3 * course.heading_sigma);
    const float bent = (s.bend - 0.5f * course.curvature) / 0.003f, twisted = s.twist / 4e-5f;
    return std::max(0.1f, 1 - 8 * std::fabs(s.tilt)) / ((1 + aside * aside) * (1 + bent * bent) * (1 + twisted * twisted));
}

/// Marks prepared for trying many shapes quickly: neighbouring marks of a stripe
/// are joined, and the numbers lie in separate arrays so that the compiler can use vector units.
class Votes {
public:
    Votes(const MarkScanner& scan, float height) : height_(height) {
        const std::vector<Mark>& marks = scan.marks();
        std::vector<int> open(scan.chains(), -1);
        std::vector<float> joined;
        for (const Mark& m : marks) {
            const float x = height / std::max(m.theta, 0.02f);
            if (x < 3 || x > kFar) continue;
            int& k = open[static_cast<size_t>(m.chain)];
            if (k < 0) {
                k = static_cast<int>(a_.size());
                a_.push_back(0); theta_.push_back(0); weight_.push_back(0); joined.push_back(0);
                slope_.push_back(m.slope);
                tolerance_.push_back(1 / (0.12f + std::min(m.slope_sigma, 10.0f)));
            }
            const size_t i = static_cast<size_t>(k);
            a_[i] += m.a;
            theta_[i] += m.theta;
            weight_[i] += m.weight * std::clamp(x / 10, 0.5f, 3.0f);      // far rows are few but tell the course
            joined[i] += 1;
            if (joined[i] > 2) k = -1;
        }
        for (size_t i = 0; i < a_.size(); ++i) { a_[i] /= joined[i]; theta_[i] /= joined[i]; }
        bin_.resize(a_.size());
        part_.resize(a_.size());
    }
    size_t size() const { return a_.size(); }

    /// Sum of squares of the histogram over the lateral position, and of the best pair
    /// product: two lines at the distance of a lane say more than one long line.
    float sharpness(const Shape& s) {
        const size_t n = a_.size();
        const float *a = a_.data(), *theta = theta_.data(), *weight = weight_.data(), *slope = slope_.data(), *sure = tolerance_.data();
        float* bin = bin_.data();
        float* part = part_.data();
        const float per_height = 1 / height_;
        for (size_t i = 0; i < n; ++i) {
            const float t = theta[i] + s.tilt;
            const float x = height_ / (t > 0.02f ? t : 0.02f);
            const float y = (a[i] - s.heading - x * (s.bend + x * s.twist)) * x;
            const float miss = (slope[i] - (y - s.bend * x * x) * per_height) * sure[i];
            const float b = (y + kSide) * (1 / kBin);
            bin[i] = b < 0 ? static_cast<float>(kBins) : b > static_cast<float>(kBins) ? static_cast<float>(kBins) : b;
            part[i] = weight[i] / (1 + miss * miss);
        }
        float bins[kBins + 1] = {};
        for (size_t i = 0; i < n; ++i) bins[static_cast<int>(bin[i])] += part[i];
        float sum = 0;
        for (int i = 0; i + 1 < kBins; ++i) {
            bins[i] += bins[i + 1];
            sum += bins[i] * bins[i];
        }
        float pair = 0;
        for (int lane = kNarrow; lane <= kWide; lane += 2) {
            float both = 0;
            for (int i = 0; i + lane + 1 < kBins; ++i) both += bins[i] * bins[i + lane];
            pair = std::max(pair, both);
        }
        return sum + 2 * pair;
    }

private:
    std::vector<float> a_, theta_, weight_, slope_, tolerance_, bin_, part_;
    float height_;
};

/// Metres of road covered by a row that is seen at distance d.
float rowLength(const std::vector<Row>& rows, size_t r, float d, float height) {
    const float step = r + 1 < rows.size() ? rows[r].theta - rows[r + 1].theta : 0.0011f;
    return d * d * step / height;
}

/// Solves for the inverse of a symmetric positive matrix of size n; false if it is singular.
bool invert(double a[LaneModel::kStates][LaneModel::kStates], int n) {
    // Cholesky factor in the lower half, then its inverse, then the product.
    for (int i = 0; i < n; ++i) for (int j = 0; j <= i; ++j) {
        double s = a[i][j];
        for (int k = 0; k < j; ++k) s -= a[i][k] * a[j][k];
        if (i == j) {
            if (!(s > 1e-18)) return false;
            a[i][i] = std::sqrt(s);
        } else {
            a[i][j] = s / a[j][j];
        }
    }
    for (int i = 0; i < n; ++i) {
        a[i][i] = 1 / a[i][i];
        for (int j = 0; j < i; ++j) {
            double s = 0;
            for (int k = j; k < i; ++k) s -= a[i][k] * a[k][j];
            a[i][j] = s * a[i][i];
        }
    }
    for (int i = 0; i < n; ++i) for (int j = 0; j <= i; ++j) {
        double s = 0;
        for (int k = i; k < n; ++k) s += a[k][i] * a[k][j];
        a[i][j] = s;
    }
    for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) a[i][j] = a[j][i];
    return true;
}

} // namespace

void LaneModel::reset() { *this = LaneModel(); }

float LaneModel::predictA(const Shape& s, float c0, float theta, float height) const {
    const float t = std::max(theta + s.tilt, kMinTheta), x = height / t;
    return c0 / x + s.heading + x * (s.bend + x * s.twist);
}

bool LaneModel::search(const MarkScanner& scan, float height, const Course& course) {
    reset();
    height_ = height;
    const float bend = 0.5f * course.curvature;
    Votes votes(scan, height);
    if (votes.size() < 10) return false;

    const auto score = [&](const Shape& s) { return votes.sharpness(s) * likelihood(s, course); };
    Shape best;
    float top = -1;
    for (int i = -16; i <= 16; ++i) for (int j = -4; j <= 4; ++j) {
        const Shape s{0.008f * static_cast<float>(i), bend, 0, 0.006f * static_cast<float>(j)};
        const float v = score(s);
        if (v > top) { top = v; best = s; }
    }
    const Shape coarse = best;
    for (int i = -3; i <= 3; ++i) for (int j = -2; j <= 2; ++j) for (int k = -2; k <= 2; ++k) {
        const Shape s{coarse.heading + 0.0025f * static_cast<float>(i), bend + 0.0006f * static_cast<float>(k), 0,
                      coarse.tilt + 0.002f * static_cast<float>(j)};
        const float v = score(s);
        if (v > top) { top = v; best = s; }
    }

    shape_ = best;
    cov_[0][0] = square(0.012);
    cov_[1][1] = square(6e-4);
    cov_[2][2] = square(4e-6);
    cov_[3][3] = square(0.008);
    active_ = true;
    findNewLines(scan, height);
    int lines = 0;
    for (const Line& l : lines_) lines += l.used;
    if (lines == 0) { reset(); return false; }
    update(scan, height, 0);
    return active_;
}

float LaneModel::score(const MarkScanner& scan, float height, const Course& course) const {
    return active_ ? Votes(scan, height).sharpness(shape_) * likelihood(shape_, course) : 0.0f;
}

void LaneModel::predict(float ahead, float turn, float dt, const Course& course) {
    moved_ = ahead;
    dt_ = dt;
    const float speed = dt > 0 ? ahead / dt : 0;
    own_bend_ = 0.5f * course.curvature;
    heading_sigma_ = course.heading_sigma;
    own_bend_sigma_ = std::min(0.5f * (0.0006f + 0.02f / std::max(speed, 1.0f)), 0.0015f);
    if (!active_) return;
    const float d = ahead;
    double f[kStates][kStates] = {};
    f[0][0] = 1; f[0][1] = 2 * d; f[0][2] = 3 * d * d;
    f[1][1] = 1; f[1][2] = 3 * d;
    f[2][2] = std::exp(-d / 60);
    f[3][3] = std::exp(-dt / 0.7f);
    for (int i = 0; i < kLines; ++i) {
        const int k = kShape + i;
        f[k][k] = 1; f[k][0] = d; f[k][1] = d * d; f[k][2] = d * d * d;
        lines_[i].c0 += d * (shape_.heading + d * (shape_.bend + d * shape_.twist));
    }
    shape_.heading += d * (2 * shape_.bend + 3 * d * shape_.twist) - turn;
    shape_.bend += 3 * d * shape_.twist;
    shape_.twist *= static_cast<float>(f[2][2]);
    shape_.tilt *= static_cast<float>(f[3][3]);

    double t[kStates][kStates] = {};
    for (int i = 0; i < kStates; ++i) for (int k = 0; k < kStates; ++k) if (f[i][k] != 0)
        for (int j = 0; j < kStates; ++j) t[i][j] += f[i][k] * cov_[k][j];
    for (int i = 0; i < kStates; ++i) for (int j = 0; j < kStates; ++j) {
        double s = 0;
        for (int k = 0; k < kStates; ++k) s += t[i][k] * f[j][k];
        cov_[i][j] = s;
    }
    const double way = std::max(0.2, static_cast<double>(d));
    cov_[0][0] += square(0.004) * dt + square(0.0006) * way;
    cov_[1][1] += square(4e-5) * way;
    // The faster the road is driven, the more slowly its curvature changes.
    cov_[2][2] += square(std::clamp(0.1f / (speed * speed * speed + 1), 1.5e-6f, 1.5e-5f)) * (1 - square(f[2][2]) + 1e-3);
    cov_[3][3] += square(0.007) * (1 - square(f[3][3]));
    for (int i = 0; i < kLines; ++i) cov_[kShape + i][kShape + i] += square(0.008) * way + square(0.02) * dt;
}

void LaneModel::rebase(float height_ratio, float pitch_change, float yaw_change) {
    if (!active_) return;
    shape_.heading += yaw_change;
    shape_.tilt -= pitch_change;
    shape_.bend /= height_ratio;
    shape_.twist /= height_ratio * height_ratio;
    for (Line& l : lines_) l.c0 *= height_ratio;
}

int LaneModel::addLine(float c0, float sigma) {
    for (int i = 0; i < kLines; ++i) {
        if (lines_[i].used) continue;
        lines_[i] = Line();
        lines_[i].used = true;
        lines_[i].c0 = c0;
        for (int k = 0; k < kStates; ++k) cov_[kShape + i][k] = cov_[k][kShape + i] = 0;
        cov_[kShape + i][kShape + i] = square(sigma);
        return i;
    }
    return -1;
}

void LaneModel::removeLine(int i) {
    lines_[i] = Line();
    for (int k = 0; k < kStates; ++k) cov_[kShape + i][k] = cov_[k][kShape + i] = 0;
}

void LaneModel::update(const MarkScanner& scan, float height, float news) {
    if (!active_) return;
    height_ = height;
    int state[kStates], n = kShape;               // compact order of the states in use
    for (int i = 0; i < kShape; ++i) state[i] = i;
    int column[kLines];
    for (int i = 0; i < kLines; ++i) if (lines_[i].used) { column[i] = n; state[n++] = kShape + i; }

    double prior[kStates][kStates];
    for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) prior[i][j] = cov_[state[i]][state[j]];
    if (!invert(prior, n)) { reset(); return; }

    double x0[kStates], x[kStates];
    x0[0] = shape_.heading; x0[1] = shape_.bend; x0[2] = shape_.twist; x0[3] = shape_.tilt;
    for (int i = 0; i < kLines; ++i) if (lines_[i].used) x0[column[i]] = lines_[i].c0;
    std::copy(x0, x0 + n, x);

    double post[kStates][kStates];
    constexpr int kRounds = 3;
    for (int round = 0; round < kRounds; ++round) {
        used_.clear();
        double h[kStates][kStates], g[kStates];
        for (int i = 0; i < n; ++i) {
            g[i] = 0;
            for (int j = 0; j < n; ++j) { h[i][j] = prior[i][j]; g[i] += prior[i][j] * (x0[j] - x[j]); }
        }
        // The course should match the car's own movement. Weak, because it is stated again in every picture.
        const double again = std::min(1.0, dt_ / 0.5);
        h[0][0] += again / square(heading_sigma_);
        g[0] -= again * x[0] / square(heading_sigma_);
        h[1][1] += again / square(own_bend_sigma_);
        g[1] += again * (own_bend_ - x[1]) / square(own_bend_sigma_);

        const Shape s{static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2]), static_cast<float>(x[3])};
        const float open = round == 0 ? 1.6f : 1.0f;
        for (const Mark& m : scan.marks()) {
            const float t = std::max(m.theta + s.tilt, kMinTheta), d = height / t;
            if (d < 3 || d > 55) continue;
            int line = -1;
            float miss = 1e9f;
            const float course = s.heading + d * (s.bend + d * s.twist);
            for (int i = 0; i < kLines; ++i) if (lines_[i].used) {
                const float r = m.a - course - static_cast<float>(x[column[i]]) / d;
                if (std::fabs(r) < std::fabs(miss)) { miss = r; line = i; }
            }
            // Accuracy of a mark: about one pixel, and 4 cm on the road.
            const float noise = static_cast<float>(std::sqrt(square(0.0014) + square(0.04f / d)));
            if (line < 0 || std::fabs(miss) > open * std::min(3.5f * noise + 0.004f, 0.35f / d + 0.002f)) continue;
            const double robust = 1 / (1 + square(miss / (2 * noise)));
            // Rows next to each other repeat the same information.
            const double c0 = x[column[line]];
            const float  fits = agreement(m.slope, m.slope_sigma, static_cast<float>(c0), s.bend, d, height);
            const double w = m.weight * fits * robust / (6 * square(noise));
            double j[4] = {1, d, d * d, (c0 - d * d * (s.bend + 2 * d * s.twist)) / height};
            const double jl = 1 / d;
            const int c = column[line];
            for (int p = 0; p < 4; ++p) {
                for (int q = 0; q <= p; ++q) h[p][q] += w * j[p] * j[q];
                h[c][p] += w * jl * j[p];
                g[p] += w * j[p] * miss;
            }
            h[c][c] += w * jl * jl;
            g[c] += w * jl * miss;
            used_.push_back({m.a, m.theta, noise, line});
        }
        for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) h[i][j] = h[j][i];
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) post[i][j] = h[i][j];
        if (!invert(post, n)) { reset(); return; }
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) x[i] += post[i][j] * g[j];
    }
    shape_ = {static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2]), static_cast<float>(x[3])};
    for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) cov_[state[i]][state[j]] = post[i][j];
    for (int i = 0; i < kLines; ++i) if (lines_[i].used) lines_[i].c0 = static_cast<float>(x[column[i]]);

    judge(scan, height, news);
    findNewLines(scan, height);
    bool any = false;
    for (const Line& l : lines_) any |= l.used;
    if (!any || std::fabs(shape_.heading) > 0.3f || std::fabs(shape_.tilt) > 0.06f) reset();
}

void LaneModel::judge(const MarkScanner& scan, float height, float news) {
    hits_.assign(scan.rows().size(), Hits());
    for (Line& l : lines_) { l.hits = 0; l.x_begin = l.x_end = 0; }

    for (const Mark& m : scan.marks()) {
        const float t = std::max(m.theta + shape_.tilt, kMinTheta), d = height / t;
        if (d > 55) continue;
        const float y = (m.a - shape_.heading - d * (shape_.bend + d * shape_.twist)) * d;
        if (agreement(m.slope, m.slope_sigma, y, shape_.bend, d, height) < 0.3f) continue;
        const float gate = 0.13f + 0.0022f * d;
        Hits& row = hits_[static_cast<size_t>(m.row)];
        for (int i = 0; i < kLines; ++i) {
            Line& l = lines_[i];
            if (!l.used) continue;
            const float   off = y - l.c0;
            const uint8_t bit = static_cast<uint8_t>(1u << i);
            if (std::fabs(off) < gate) {
                row.on |= bit;
                if (l.hits == 0) l.x_begin = d;
                l.x_end = std::max(l.x_end, d);
                ++l.hits;
            } else if (std::fabs(off + 0.6f) < gate) {
                row.left |= bit;
            } else if (std::fabs(off - 0.6f) < gate) {
                row.right |= bit;
            }
        }
    }
    const float fresh = 1 - std::exp(-(moved_ / 12 + dt_ / 1.5f));
    const float slow = 1 - std::exp(-(moved_ / 25 + dt_ / 10)), quick = 1 - std::exp(-dt_ / 0.15f);
    for (int i = 0; i < kLines; ++i) {
        Line& l = lines_[i];
        if (!l.used) continue;
        const unsigned bit = 1u << i;
        float all = 0, got = 0, near = 0, near_got = 0, beside = 0;      // metres of road
        for (size_t r = 0; r < hits_.size(); ++r) {
            const Row&  row = scan.rows()[r];
            const float d = height / std::max(row.theta + shape_.tilt, kMinTheta);
            if (d > kJudge) break;
            const float a = predictA(shape_, l.c0, row.theta, height);
            if (a < row.a_min || a > row.a_max) continue;                // outside the picture
            const float length = rowLength(scan.rows(), r, d, height);
            const bool  hit = hits_[r].on & bit;
            all += length;
            got += hit ? length : 0;
            beside += (hits_[r].left & bit ? length : 0) + (hits_[r].right & bit ? length : 0);
            if (d < kNear) { near += length; near_got += hit ? length : 0; }
        }
        const float a = l.metres == 0 ? 1.0f : fresh;
        l.cover += a * ((all > 3 ? got / all : 0) - l.cover);
        l.chance += a * ((all > 3 ? 0.5f * beside / all : 0) - l.chance);
        if (near > 1.5f) {
            l.cover_near += (l.metres == 0 ? 1.0f : slow) * (near_got / near - l.cover_near);
            l.cover_now += (l.metres == 0 ? 1.0f : quick) * (near_got / near - l.cover_now);
        }
        l.metres += std::max(moved_, 0.01f);
        // A slow car sees the same chance patterns and vehicles beside it again and again: that proves little.
        const float gain = std::clamp((l.cover - 1.2f * l.chance) / 0.12f, -1.0f, 1.0f);
        l.proof = std::clamp(l.proof + (moved_ / 10 + (gain > 0 ? news * dt_ : dt_)) * gain, 0.0f, 1.0f);
        const int k = kShape + i;
        l.sigma = static_cast<float>(std::sqrt(cov_[k][k]));
        const double x = 25;
        const double j[kShape + 1] = {x, x * x, x * x * x, 0, 1};
        const int id[kShape + 1] = {0, 1, 2, 3, k};
        double far = 0;
        for (int p = 0; p <= kShape; ++p) for (int q = 0; q <= kShape; ++q) far += j[p] * j[q] * cov_[id[p]][id[q]];
        l.sigma_far = static_cast<float>(std::sqrt(std::max(0.0, far)));
        const bool chance = l.metres > 12 && l.cover < 1.2f * l.chance;
        if (l.cover < 0.04f || chance || l.sigma > 0.5f || std::fabs(l.c0) > kSide) removeLine(i);
    }
    for (int i = 0; i < kLines; ++i) for (int j = 0; j < kLines; ++j)
        if (i != j && lines_[i].used && lines_[j].used && std::fabs(lines_[i].c0 - lines_[j].c0) < 0.4f &&
            lines_[i].cover * std::min(lines_[i].metres, 50.0f) <= lines_[j].cover * std::min(lines_[j].metres, 50.0f)) removeLine(i);
}

void LaneModel::findNewLines(const MarkScanner& scan, float height) {
    float bins[kBins + 2] = {};
    float total = 0;
    for (const Mark& m : scan.marks()) {
        const float t = std::max(m.theta + shape_.tilt, kMinTheta), d = height / t;
        if (d > kJudge || d < 3) continue;
        const float y = (m.a - shape_.heading - d * (shape_.bend + d * shape_.twist)) * d;
        const float b = (y + kSide) / kBin;
        if (b < 0 || b >= static_cast<float>(kBins)) continue;
        const float fits = agreement(m.slope, m.slope_sigma, y, shape_.bend, d, height);
        bins[static_cast<int>(b)] += m.weight * fits * rowLength(scan.rows(), static_cast<size_t>(m.row), d, height);
        total += m.weight;
    }
    if (total < 5) return;
    for (int round = 0; round < kLines; ++round) {
        int top = -1;
        float metres = 0;
        for (int b = 1; b + 1 < kBins; ++b) {
            const float v = bins[b - 1] + bins[b] + bins[b + 1];
            if (v > metres) { metres = v; top = b; }
        }
        if (top < 0 || metres < 2.5f) return;
        const float sum = bins[top - 1] + bins[top] + bins[top + 1];
        const float y = ((bins[top + 1] - bins[top - 1]) / sum + static_cast<float>(top) + 0.5f) * kBin - kSide;
        float beside = 0;
        for (int b = std::max(0, top - 8); b <= std::min(kBins - 1, top + 8); ++b) if (std::abs(b - top) > 2) beside += bins[b];
        for (int b = std::max(0, top - 2); b <= std::min(kBins - 1, top + 2); ++b) bins[b] = 0;
        bool known = false;
        for (const Line& l : lines_) known |= l.used && std::fabs(l.c0 - y) < 0.4f;
        if (known || metres < 1.2f * beside) continue;
        if (addLine(y, 0.12f) < 0) return;
    }
}

bool LaneModel::meet(float& heading, float& tilt, float& sigma_heading, float& sigma_tilt) const {
    if (!active_ || used_.size() < 20) return false;
    // Unknowns: heading, tilt, bend and the position of every line. Only the bend has
    // a prior, from the yaw rate: a short piece of road cannot tell it from the heading.
    double h[kStates][kStates] = {}, g[kStates] = {};
    int column[kLines], n = 3;
    float lowest = 1e9f, highest = -1e9f;
    for (int i = 0; i < kLines; ++i) {
        column[i] = -1;
        if (!lines_[i].used || lines_[i].hits < 12 || lines_[i].proof < 0.5f) continue;
        column[i] = n++;
        lowest = std::min(lowest, lines_[i].c0);
        highest = std::max(highest, lines_[i].c0);
    }
    if (n < 5 || highest - lowest < 2) return false;
    double sum = 0, count = 0;
    for (const Used& u : used_) {
        if (column[u.line] < 0) continue;
        const Line& l = lines_[u.line];
        const float t = std::max(u.theta + shape_.tilt, kMinTheta), d = height_ / t;
        const double r = u.a - predictA(shape_, l.c0, u.theta, height_);
        const double w = 1 / (6 * square(u.noise) * (1 + square(r / (2 * u.noise))));
        const double j[4] = {1, (l.c0 - d * d * (shape_.bend + 2 * d * shape_.twist)) / height_, d, 1 / d};
        const int id[4] = {0, 1, 2, column[u.line]};
        for (int p = 0; p < 4; ++p) { for (int q = 0; q < 4; ++q) h[id[p]][id[q]] += w * j[p] * j[q]; g[id[p]] += w * j[p] * r; }
        sum += w * r * r;
        count += 1;
    }
    const double bend_sigma = 0.25 * own_bend_sigma_;
    h[2][2] += 1 / square(bend_sigma);
    g[2] += (own_bend_ - shape_.bend) / square(bend_sigma);
    if (count < 20 || !invert(h, n)) return false;
    double dh = 0, dt = 0;
    for (int i = 0; i < n; ++i) { dh += h[0][i] * g[i]; dt += h[1][i] * g[i]; }
    const double loose = std::max(1.0, 6 * sum / count);
    heading = shape_.heading + static_cast<float>(dh);
    tilt = shape_.tilt + static_cast<float>(dt);
    sigma_heading = static_cast<float>(std::sqrt(h[0][0] * loose));
    sigma_tilt = static_cast<float>(std::sqrt(h[1][1] * loose));
    return true;
}

} // namespace lanes
} // namespace miles
