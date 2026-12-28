#ifndef MILES_TESTS_STREET_SAMPLES_HPP
#define MILES_TESTS_STREET_SAMPLES_HPP

/// An invented street that lies still while a car drives through it, as the map of the surroundings gives it.

#include "miles/surroundings.hpp"
#include <algorithm>
#include <cmath>
#include <random>

namespace samples {

using namespace miles;

class Street {
public:
    /// `noise` = 1: cells and places waver as with a real camera.
    explicit Street(float noise = 0, uint32_t seed = 3) : noise_(noise), random_(seed) {}

    double u = 0, v = 0, heading = 0;      ///< The car, in axes that lie still
    uint32_t axes = 7;
    LightColour light = LightColour::RED;

    void drive(double speed, double yaw_rate, double dt) {
        u += speed * dt * std::cos(heading + yaw_rate * dt / 2);
        v += speed * dt * std::sin(heading + yaw_rate * dt / 2);
        heading += yaw_rate * dt;
    }
    void toCar(double a, double b, double& x, double& y) const {
        x = std::cos(heading) * (a - u) + std::sin(heading) * (b - v);
        y = std::cos(heading) * (b - v) - std::sin(heading) * (a - u);
    }

    /// What lies at a place: a road of 8 m, one across every 80 m, pavements and grass.
    static Surface kind(double a, double b) {
        const double across = std::fabs(std::remainder(a, 80.0));
        if (std::fabs(b) < 4 || across < 3) return std::fabs(b) < 0.3 && across > 6 ? Surface::MARKING : across > 4 && across < 7 && std::fabs(b) < 4 ? Surface::CROSSING : Surface::ROAD;
        if (std::fabs(b) < 6.5 || across < 5) return Surface::SIDEWALK;
        return Surface::GREEN;
    }
    static constexpr double kLightAt = 74, kLampAt = 20, kHouseAt = 12;      ///< First of each; the next ones 80, 40 and 25 m on

    std::shared_ptr<const Surroundings> at(Time t) {
        auto s = std::make_shared<Surroundings>();
        s->t = t;
        s->axes = axes;
        s->u = u; s->v = v; s->turned = static_cast<float>(heading);
        s->ground = ground();
        const auto thing = [&](ThingKind what, uint32_t id, double a, double b, float size, float height, double turn) {
            double x, y;
            toCar(a, b, x, y);
            if (x < -20 || x > 70) return;
            Thing o;
            o.id = id; o.kind = what;
            o.x = static_cast<float>(x) + n(0.03f); o.y = static_cast<float>(y) + n(0.03f);
            o.width = size + n(0.02f); o.depth = 0.3f * size; o.height = height + n(0.03f);
            o.heading = static_cast<float>(std::remainder(turn - heading, 6.283185307)) + n(0.01f);
            o.confidence = 0.9f + n(0.03f);
            if (what == ThingKind::TRAFFIC_LIGHT) { o.colour = light; o.bottom = 2.4f; o.ours = true; o.arrow = 1; }
            s->things.push_back(o);
        };
        const uint32_t first = static_cast<uint32_t>(std::max(0.0, u - 40) / 25);
        for (uint32_t i = first; i < first + 6; ++i) thing(ThingKind::BUILDING, 1000 + i, kHouseAt + 25 * i, 8, 12, 9, 0);
        for (uint32_t i = first / 2; i < first / 2 + 5; ++i) thing(ThingKind::STREET_LAMP, 2000 + i, kLampAt + 40 * i, -5, 0.3f, 8, 0);
        for (uint32_t i = first / 4; i < first / 4 + 3; ++i) thing(ThingKind::TRAFFIC_LIGHT, 3000 + i, kLightAt + 80 * i, 4.5, 0.3f, 3.3f, 3.14159265);
        for (int i = static_cast<int>(u / 80); i < static_cast<int>(u / 80) + 2; ++i) for (int side : {-1, 1}) {
            double x, y;
            toCar(80 * i, 4 * side, x, y);
            if (x < -10 || x > 50) continue;
            s->arms.push_back({static_cast<float>(x), static_cast<float>(y), static_cast<float>(std::remainder(side * 1.5707963 - heading, 6.283185307)), 6, 0.8f});
        }
        for (int side : {-1, 1}) {
            RoadEdge& e = side < 0 ? s->left : s->right;
            e.kind = EdgeKind::KERB;
            e.confidence = 0.9f;
            for (int i = static_cast<int>(u / 2) - 5; i < static_cast<int>(u / 2) + 28; ++i) {
                double x, y;
                if (std::fabs(std::remainder(2.0 * i, 80.0)) < 4) { if (!e.open.empty()) e.open.back() = 1; continue; }
                toCar(2.0 * i, 4 * side, x, y);
                e.points.push_back({static_cast<float>(x) + n(0.02f), static_cast<float>(y) + n(0.03f), 0.2f});
                e.open.push_back(0);
            }
        }
        return s;
    }

private:
    float n(float sigma) { return noise_ > 0 ? noise_ * sigma * normal_(random_) : 0; }

    /// Moves by whole cells and is laid anew after a turn, as the real one.
    std::shared_ptr<const GroundMap> ground() {
        constexpr double kCell = 0.4;
        constexpr int kRows = 250, kColumns = 150;
        if (!laid_ || std::fabs(heading - along_) > 0.26) {
            laid_ = true;
            along_ = heading;
            corner_u_ = u - 20 * std::cos(along_) + 30 * std::sin(along_);
            corner_v_ = v - 20 * std::sin(along_) - 30 * std::cos(along_);
        }
        const double c = std::cos(along_), s = std::sin(along_);
        const double r = std::floor((c * (u - corner_u_) + s * (v - corner_v_)) / kCell) - 50, k = std::round((c * (v - corner_v_) - s * (u - corner_u_)) / kCell) - 75;
        corner_u_ += kCell * (r * c - k * s);
        corner_v_ += kCell * (r * s + k * c);
        auto g = std::make_shared<GroundMap>();
        g->rows = kRows; g->columns = kColumns; g->cell = 0.4f;
        double x, y;
        toCar(corner_u_, corner_v_, x, y);
        g->x = static_cast<float>(x); g->y = static_cast<float>(y);
        g->heading = static_cast<float>(along_ - heading);
        g->version = newGroundVersion();
        g->surface.resize(kRows * kColumns);
        g->sure.resize(kRows * kColumns);
        for (int i = 0; i < kRows; ++i) for (int j = 0; j < kColumns; ++j) {
            const double a = corner_u_ + kCell * ((i + 0.5) * c - (j + 0.5) * s), b = corner_v_ + kCell * ((i + 0.5) * s + (j + 0.5) * c);
            toCar(a, b, x, y);
            const size_t at = static_cast<size_t>(i * kColumns + j);
            const double far = std::hypot(x, y);
            Surface what = x < 3 && far > 24 ? Surface::OTHER : kind(a + n(0.15f), b + n(0.15f));
            if (far > 62 || std::fabs(b) > 14) what = Surface::OTHER;
            g->surface[at] = static_cast<uint8_t>(what);
            g->sure[at] = what == Surface::OTHER ? uint8_t{0} : static_cast<uint8_t>(std::clamp(240 - 2.5 * far + static_cast<double>(n(8)), 60.0, 255.0));
        }
        return g;
    }

    float  noise_;
    bool   laid_ = false;
    double corner_u_ = 0, corner_v_ = 0, along_ = 0;
    std::mt19937 random_;
    std::normal_distribution<float> normal_{0, 1};
};

} // namespace samples

#endif
