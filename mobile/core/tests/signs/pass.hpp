#ifndef MILES_TESTS_SIGNS_PASS_HPP
#define MILES_TESTS_SIGNS_PASS_HPP

/// Drives a camera past signs that stand (or move) in a flat world and gives what the
/// network would report for every picture.
#include "miles/road.hpp"
#include "../../src/signs/sign_track.hpp"
#include <cmath>
#include <functional>
#include <random>
#include <vector>

struct Board {
    float  ahead = 60, right = 4.5f, height = 2.4f, size = 0.6f;   ///< At the start [m]
    int    kmh = 50;                 ///< 5..130, -1 = end, 0 = something else
    miles::Plate plate = miles::PLATE_NONE;
    float  speed = 0;                ///< Of a sticker on a lorry [m/s]
    bool   town = false;             ///< Yellow board, `size` is its height: 50 = town begins, -1 = ends, 0 = something else
};

inline miles::Reading readingOf(int kmh, miles::Plate plate, float sure = 0.97f) {
    miles::Reading r;
    size_t c = kmh < 0 ? miles::kEndClass : miles::kOtherClass;
    for (size_t i = 0; i < miles::kLimits.size(); ++i) if (miles::kLimits[i] == kmh) c = i;
    r.sign.fill((1 - sure) / static_cast<float>(miles::kSignClasses - 1));
    r.sign[c] = sure;
    r.plate.fill((1 - sure) / static_cast<float>(miles::PLATE_COUNT - 1));
    r.plate[plate] = sure;
    return r;
}

inline miles::Reading townReading(int kmh, float sure = 0.97f) {
    miles::Reading r;
    for (size_t c : {miles::kTownClass, miles::kTownEndClass, miles::kOtherClass}) r.sign[c] = (1 - sure) / 2;
    r.sign[kmh > 0 ? miles::kTownClass : kmh < 0 ? miles::kTownEndClass : miles::kOtherClass] = sure;
    r.plate[miles::PLATE_NONE] = 1;
    return r;
}

struct Drive {
    miles::Intrinsics cam{1280, 960, 930, 930, 639.5f, 479.5f};
    miles::CameraPose pose;
    float  speed = 20, yaw_rate = 0, rate = 10, seconds = 5;
    float  noise = 0.7f;             ///< Of centre and diameter [px]
    float  first_size = 11;          ///< Smaller signs are not found [px]
    double step_driven = 0;

    Drive() { pose.valid = true; pose.progress = 1; pose.pitch = 0.03f; pose.yaw = -0.02f; }

    /// Calls `each` with the car's place and what was seen in every picture.
    using Each = std::function<void(const miles::Spot&, const std::vector<miles::Disc>&, const std::vector<miles::Reading>&)>;
    void run(const std::vector<Board>& boards, const Each& each, unsigned seed = 1) {
        std::mt19937 rng(seed);
        std::normal_distribution<float> error(0.0f, 1.0f);
        miles::Spot car;
        const miles::RoadView view{cam, pose, 0.0f};
        const float dt = 1 / rate;
        for (float t = 0; t < seconds; t += dt) {
            std::vector<miles::Disc> discs;
            std::vector<miles::Reading> readings;
            for (const Board& b : boards) {
                const double dx = b.ahead + b.speed * t - car.x, dy = b.right - car.y, c = std::cos(car.heading), s = std::sin(car.heading);
                const auto x = static_cast<float>(c * dx + s * dy), y = static_cast<float>(c * dy - s * dx);
                float u = 0, v = 0;
                if (x < 1 || !view.toPixel(x, y, b.height, u, v)) continue;
                const float d = cam.fx * b.size / x;
                if (d < first_size || u < d / 2 || u > static_cast<float>(cam.width) - d / 2 || v < d / 2) continue;
                discs.push_back({u + noise * error(rng), v + noise * error(rng), d + noise * error(rng), 0.9f});
                if (b.town) discs.back().w = 1.5f * d;
                readings.push_back(b.town ? townReading(b.kmh) : readingOf(b.kmh, b.plate));
            }
            each(car, discs, readings);
            const float middle = car.heading + yaw_rate * dt / 2;
            car.x += speed * dt * std::cos(middle);
            car.y += speed * dt * std::sin(middle);
            car.heading += yaw_rate * dt;
            car.driven += speed * dt;
        }
    }

    std::vector<miles::PassedSign> passed(const std::vector<Board>& boards, unsigned seed = 1) {
        miles::SignTracker tracker;
        std::vector<miles::PassedSign> all;
        run(boards, [&](const miles::Spot& car, const std::vector<miles::Disc>& d, const std::vector<miles::Reading>& r) {
            for (const auto& p : tracker.update(cam, pose, 0, car, d, r)) all.push_back(p);
        }, seed);
        return all;
    }
};

#endif
