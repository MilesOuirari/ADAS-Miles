#include "sighted_place.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace world {
namespace {
constexpr double kOutlier = 3.0;           ///< Beyond this many sigmas a look loses weight
constexpr double kNearest = 3.0;           ///< Closer things are treated as if they were this far away [m]
}

SightedPlace::SightedPlace(const Place& car, float lens, float right, float down, float range, float range_sigma) {
    car.out(range, right * range, s_[0], s_[1]);
    s_[2] = lens - down * range;
    // Long along the line of sight, narrow across.
    const double c = std::cos(car.h), s = std::sin(car.h);
    const Row along = {c - right * s, s + right * c, -static_cast<double>(down)};
    const double wide = 0.01 * range + 0.1;
    for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j)
        p_[i][j] = along[i] * along[j] * range_sigma * range_sigma + (i == j ? wide * wide : 0);
}

SightedPlace::Line SightedPlace::line(const Place& car, float lens, float right, float down, float angle_sigma) const {
    const double c = std::cos(car.h), s = std::sin(car.h), slant = std::sqrt(1 + static_cast<double>(right) * right);
    const double ahead = std::max(kNearest, (s_[0] - car.u) * c + (s_[1] - car.v) * s);
    Line l;
    l.across = {(-s - right * c) / slant, (c - right * s) / slant, 0};
    l.across_value = l.across[0] * car.u + l.across[1] * car.v;
    l.across_sigma = angle_sigma * ahead / slant;
    l.height = {down * c, down * s, 1};                                   // z = lens - down * ahead
    l.height_value = lens + down * (c * car.u + s * car.v);
    l.height_sigma = angle_sigma * ahead;
    return l;
}

double SightedPlace::variance(const Row& h) const {
    double sum = 0;
    for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j) sum += h[i] * p_[i][j] * h[j];
    return sum;
}

void SightedPlace::correct(const Row& h, double miss, double sigma) {
    Row ph{};
    for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j) ph[i] += p_[i][j] * h[j];
    const double total = std::max(variance(h) + sigma * sigma, miss * miss / (kOutlier * kOutlier));
    if (!(total > 1e-12) || !std::isfinite(miss)) return;
    for (size_t i = 0; i < 3; ++i) s_[i] += ph[i] / total * miss;
    for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j) p_[i][j] -= ph[i] * ph[j] / total;
    for (size_t i = 0; i < 3; ++i) p_[i][i] += 1e-5;                      // the own movement is never exact
}

float SightedPlace::misfit(const Place& car, float lens, float right, float down, float angle_sigma) const {
    const bool high = std::isfinite(down);
    const Line l = line(car, lens, right, high ? down : 0, angle_sigma);
    const double a = miss(l.across, l.across_value), h = high ? miss(l.height, l.height_value) : 0;
    double sum = a * a / (variance(l.across) + l.across_sigma * l.across_sigma);
    if (high) sum += h * h / (variance(l.height) + l.height_sigma * l.height_sigma);
    return static_cast<float>(sum);
}

void SightedPlace::direction(const Place& car, float lens, float right, float down, float angle_sigma) {
    const bool high = std::isfinite(down);
    const Line l = line(car, lens, right, high ? down : 0, angle_sigma);
    correct(l.across, miss(l.across, l.across_value), l.across_sigma);
    if (high) correct(l.height, miss(l.height, l.height_value), l.height_sigma);
}

void SightedPlace::distance(const Place& car, float range, float sigma) {
    const Row ahead = {std::cos(car.h), std::sin(car.h), 0};
    correct(ahead, miss(ahead, range + ahead[0] * car.u + ahead[1] * car.v), sigma);
}

float SightedPlace::sigma() const {
    const double a = p_[0][0], b = p_[0][1], c = p_[1][1];
    return static_cast<float>(std::sqrt(std::max(0.0, (a + c) / 2 + std::hypot((a - c) / 2, b))));
}

float SightedPlace::sigmaAhead(const Place& car, float& ahead) const {
    const Row h = {std::cos(car.h), std::sin(car.h), 0};
    ahead = static_cast<float>((s_[0] - car.u) * h[0] + (s_[1] - car.v) * h[1]);
    return static_cast<float>(std::sqrt(std::max(0.0, variance(h))));
}

} // namespace world
} // namespace miles
