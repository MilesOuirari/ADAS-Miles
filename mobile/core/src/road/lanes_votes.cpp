#include "lanes_votes.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace lanes {
namespace {
constexpr float kMemory = 2.5f;        // s
constexpr int   kApart = 4;            // cells between two different points
}

void VanishingVotes::reset() { *this = VanishingVotes(); }

void VanishingVotes::add(const std::vector<Segment>& segments, float age) {
    const float keep = std::exp(-std::max(0.0f, age) / kMemory);
    for (float& v : votes_) v *= keep;
    for (float& v : lean_) v *= keep;
    for (float& v : lean2_) v *= keep;
    for (Kept& k : kept_) k.weight *= keep;

    for (const Segment& s : segments) {
        if (s.sigma_slope > 0.12f * (1 + s.slope * s.slope)) continue;
        // Long stripes in the picture point exactly; grass and cars give many short ones.
        const float length = std::clamp((s.q_near - s.q_far - 0.012f) / 0.033f, 0.0f, 1.0f), weight = length * length;
        if (weight <= 0) continue;
        const float angle = std::atan(s.slope);
        kept_[static_cast<size_t>(next_)] = {s, weight};
        next_ = (next_ + 1) % kKeep;
        // The point lies above the stripe. Walk along the steeper direction of the cells.
        const int j_end = std::min(kCells - 1, static_cast<int>((s.q_far + 0.01f + kEdge) / kCell));
        for (int j = 0; j <= j_end; ++j) {
            const float q = (static_cast<float>(j) + 0.5f) * kCell - kEdge;
            const float p = s.p_near + s.slope * (q - s.q_near);
            const float across = std::cos(angle);                  // distance between line and cell centre
            const float blur = s.sigma_slope * (s.q_near - q) * across;
            const float w = weight / (1.0f + blur * blur / (kCell * kCell));
            const int   reach = std::min(6, static_cast<int>(1.0f / across));
            const int   mid = static_cast<int>(std::floor((p + kEdge) / kCell));
            for (int i = std::max(0, mid - reach); i <= std::min(kCells - 1, mid + reach); ++i) {
                const float d = ((static_cast<float>(i) + 0.5f) * kCell - kEdge - p) * across / kCell;
                if (std::fabs(d) > 1) continue;
                const float add = w * (1 - std::fabs(d));
                const size_t k = static_cast<size_t>(j * kCells + i);
                votes_[k] += add;
                lean_[k]  += add * angle;
                lean2_[k] += add * angle * angle;
            }
        }
    }
}

bool VanishingVotes::find(float& p, float& q, float& confidence) const {
    confidence = 0;
    // Stripes of one direction agree along a whole line: only crossing ones mark a point.
    const auto score = [this](int i, int j) {
        const size_t k = static_cast<size_t>(j * kCells + i);
        const float n = votes_[k];
        if (n < 1) return 0.0f;
        const float mean = lean_[k] / n, spread = lean2_[k] / n - mean * mean;
        return n * std::min(1.0f, spread / 0.3f);
    };
    float best = 0, second = 0;
    int bi = -1, bj = -1;
    for (int j = 0; j < kCells; ++j) for (int i = 0; i < kCells; ++i) {
        const float s = score(i, j);
        if (s > best) { best = s; bi = i; bj = j; }
    }
    if (best < 4) return false;
    for (int j = 0; j < kCells; ++j) for (int i = 0; i < kCells; ++i)
        if (std::abs(i - bi) > kApart || std::abs(j - bj) > kApart) second = std::max(second, score(i, j));

    p = (static_cast<float>(bi) + 0.5f) * kCell - kEdge;
    q = (static_cast<float>(bj) + 0.5f) * kCell - kEdge;
    // Exact point: least squares over the stripes that pass close by.
    for (int round = 0; round < 3; ++round) {
        double a = 0, b = 0, c = 0, d = 0, e = 0;
        for (const Kept& k : kept_) {
            if (k.weight < 0.02f) continue;
            const float across = 1.0f / std::sqrt(1 + k.s.slope * k.s.slope);
            const float miss = (k.s.p_near + k.s.slope * (q - k.s.q_near) - p) * across;
            if (std::fabs(miss) > 1.2f * kCell) continue;
            const double blur = k.s.sigma_slope * (k.s.q_near - q) * across;
            const double w = k.weight / (4e-6 + blur * blur);
            const double jp = across, jq = -across * k.s.slope, r = across * (k.s.p_near - k.s.slope * k.s.q_near);
            a += w * jp * jp; b += w * jp * jq; c += w * jq * jq;
            d += w * jp * r;  e += w * jq * r;
        }
        const double det = a * c - b * b;
        if (!(det > 1e-4 * (a + c) * (a + c))) return false;
        const float np = static_cast<float>((c * d - b * e) / det), nq = static_cast<float>((a * e - b * d) / det);
        if (std::fabs(np - p) > 2 * kCell || std::fabs(nq - q) > 2 * kCell) return false;
        p = np;
        q = nq;
    }
    confidence = std::clamp((best / std::max(second, 1.0f) - 1.1f) / 0.5f, 0.0f, 1.0f) * std::min(1.0f, best / 12);
    return confidence > 0.05f;
}

} // namespace lanes
} // namespace miles
