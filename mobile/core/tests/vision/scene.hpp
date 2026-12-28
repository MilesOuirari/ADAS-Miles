#ifndef MILES_TESTS_VISION_SCENE_HPP
#define MILES_TESTS_VISION_SCENE_HPP

/// Road users as solid boxes on a flat road, seen by a perfect camera: what the
/// detector would deliver, with errors only where a test adds them.
#include "miles/road.hpp"
#include "miles/tracker.hpp"
#include <algorithm>
#include <cmath>
#include <random>

namespace scene {

using namespace miles;

struct Body {
    float ahead = 30, right = 0;           ///< Near end from our front bumper, middle from our middle line [m]
    float speed = 0;                       ///< Along our direction, relative to us [m/s]
    float width = 1.83f, height = 1.43f, length = 4.4f;
    ObjClass cls = ObjClass::CAR;
    float sideways = 0;                    ///< Speed to the right [m/s]
    float score = 0.8f;
    /// The wheels and the full width begin this far beyond the near end [m].
    float round = 0.5f;
    /// The detector frames sometimes more, sometimes less of it, relative, changing within about a second.
    float wander = 0;
    float too_wide = 0, too_tall = 0;      ///< Momentary, set by Run
};

struct Camera {
    Intrinsics   cam{1280, 960, 1000, 1000, 639.5f, 479.5f};
    CameraPose   pose;
    VehicleShape car;
    float        true_pitch_error = 0;     ///< What the calibration got wrong [rad]
    float        true_height_error = 0;    ///< The same for the height of the lens, relative
    float        noise = 0;                ///< Of every box edge [px]
    std::mt19937 random{1};

    Camera() {
        pose.pitch = 0.05f;
        pose.yaw = -0.02f;
        pose.roll = 0.01f;
        pose.height = 1.3f;
        pose.progress = 1;
        pose.valid = true;
    }

    /// False if the body is not in the picture.
    bool see(const Body& b, Detection& d) {
        RoadView view{cam, pose, 0};
        view.pose.pitch += true_pitch_error;
        view.pose.height *= 1 + true_height_error;
        const float x = b.ahead + car.lens_to_bumper, y = b.right - car.lens_offset;
        const float width = b.width * (1 + b.too_wide), height = b.height * (1 + b.too_tall);
        Box box{1e9f, 1e9f, -1e9f, -1e9f};
        for (float dx : {0.0f, b.length}) for (float side : {-0.5f, 0.5f}) for (float z : {0.0f, height}) {
            float u, v;
            if (!view.toPixel(x + (dx > 0 ? dx - b.round : b.round), y + side * width, z, u, v)) return false;
            box = {std::min(box.x0, u), std::min(box.y0, v), std::max(box.x1, u), std::max(box.y1, v)};
        }
        std::normal_distribution<float> n(0, 1);
        for (float* e : {&box.x0, &box.y0, &box.x1, &box.y1}) *e += noise * n(random);
        const float w = static_cast<float>(cam.width), h = static_cast<float>(cam.height);
        d.truncated = box.x0 < 0 || box.y0 < 0 || box.x1 > w - 1 || box.y1 > h - 1;
        box = {std::max(box.x0, 0.0f), std::max(box.y0, 0.0f), std::min(box.x1, w - 1), std::min(box.y1, h - 1)};
        if (box.width() < 3 || box.height() < 3) return false;
        d.box = box;
        d.cls = b.cls;
        d.score = b.score;
        return true;
    }
};

/// Runs a tracker over moving bodies, ten pictures per second.
struct Run {
    Camera    camera;
    Tracker   tracker;
    EgoMotion ego;
    LaneState lanes;
    Time      t = 100;
    std::vector<Body> bodies;

    explicit Run(float speed = 25) {
        ego.speed = speed;
        ego.speed_sigma = 0.2f;
    }

    /// One picture; `drop` removes detections before the tracker sees them.
    template <class Drop> void step(Drop drop, float dt = 0.1f) {
        t += dt;
        ego.t = t;
        ego.speed += ego.accel * dt;
        std::vector<Detection> seen;
        for (size_t i = 0; i < bodies.size(); ++i) {
            Body& b = bodies[i];
            b.speed -= ego.accel * dt;
            b.ahead += b.speed * dt;
            // In a bend the world turns the other way.
            b.right += b.sideways * dt - ego.yaw_rate * dt * (b.ahead + camera.car.lens_to_bumper);
            if (b.wander > 0) {
                std::normal_distribution<float> n(0, b.wander);
                const float keep = std::exp(-dt), fresh = std::sqrt(1 - keep * keep);
                b.too_wide = keep * b.too_wide + fresh * n(camera.random);
                b.too_tall = keep * b.too_tall + fresh * n(camera.random);
            }
            Detection d;
            if (camera.see(b, d) && !drop(i, d)) seen.push_back(d);
        }
        tracker.update(t, camera.cam, camera.pose, ego, lanes, seen);
    }
    void step() { step([](size_t, Detection&) { return false; }); }
    void run(float seconds) { for (int i = 0; i < static_cast<int>(seconds * 10 + 0.5f); ++i) step(); }

    const Track* find(const std::vector<Track>& all, const Body& b) const {
        const Track* best = nullptr;
        for (const Track& o : all)
            if (std::fabs(o.y - b.right) < 1.5f && std::fabs(o.x - b.ahead) < 0.4f * b.ahead + 3 &&
                (!best || std::fabs(o.x - b.ahead) < std::fabs(best->x - b.ahead))) best = &o;
        return best;
    }
};

} // namespace scene

#endif
