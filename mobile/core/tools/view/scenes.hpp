#ifndef MILES_TOOLS_VIEW_SCENES_HPP
#define MILES_TOOLS_VIEW_SCENES_HPP

/**
 * @file scenes.hpp
 * @brief Invented situations for pictures and tests of the 3D view.
 */

#include "miles/types.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace miles::view {

class SceneMaker {
public:
    explicit SceneMaker(float speed = 0) {
        s_.ego.speed = speed;
        s_.ego.speed_sigma = 0.2f;
        s_.pose.progress = 1;
        s_.pose.valid = true;
    }
    /// Lines of a road with `width` wide lanes; `offset` = own car right of the lane's middle.
    SceneMaker& lanes(float width, float curvature = 0, float reach = 70, bool left_solid = false, bool right_solid = false, float offset = 0) {
        const auto line = [&](float side, bool dashed) {
            LaneLine l;
            l.c0 = side * width - offset;
            l.c2 = 0.5f * curvature;
            l.x_begin = 6; l.x_end = reach;
            l.confidence = 0.95f;
            l.dashed = dashed;
            return l;
        };
        s_.lanes.left = line(-0.5f, !left_solid);
        s_.lanes.right = line(0.5f, !right_solid);
        s_.lanes.width = width;
        s_.lanes.curvature = curvature;
        s_.lanes.valid = true;
        return *this;
    }
    SceneMaker& outer(bool left, bool right, bool dashed = false) {
        const auto next = [&](LaneLine l, float side) {
            l.c0 += side * s_.lanes.width;
            l.dashed = dashed;
            l.x_end *= 0.85f;
            l.confidence = 0.75f;
            return l;
        };
        if (left)  s_.lanes.left2  = next(s_.lanes.left, -1);
        if (right) s_.lanes.right2 = next(s_.lanes.right, 1);
        return *this;
    }
    /// `x` from the own bumper, `y` relative to the road's bend, `vx` relative speed.
    SceneMaker& add(ObjClass cls, float x, float y, float vx = 0, float vy = 0, bool reliable = true) {
        static constexpr float kSize[][3] = {{4.4f, 1.84f, 1.52f}, {10.0f, 2.5f, 3.6f}, {11.5f, 2.5f, 3.1f}, {2.2f, 0.82f, 1.65f}, {1.8f, 0.62f, 1.75f}, {0.5f, 0.56f, 1.75f}};
        Track t;
        t.id = static_cast<uint32_t>(s_.tracks.size()) + 1;
        t.cls = cls;
        t.x = x;
        t.y = y + s_.lanes.pathAt(x + 1.7f);
        t.vx = vx; t.vy = vy;
        const auto& size = kSize[static_cast<size_t>(cls)];
        t.length = size[0]; t.width = size[1]; t.height = size[2];
        t.age = 5; t.score = 0.9f; t.sigma_x = 0.03f * x;
        t.reliable = reliable;
        t.in_path = std::fabs(y) < 1.5f;
        if (vx < -0.1f) t.ttc = -x / vx;
        // As the tracker says it: the way it moves, and of one that stands as the road runs.
        const float over = s_.ego.speed + vx;
        t.heading = std::hypot(over, vy) > 1 ? std::atan2(vy, over) : 0;
        t.heading_sigma = cls == ObjClass::PERSON ? 0.4f : 0.12f;
        s_.tracks.push_back(t);
        return *this;
    }
    /// Not seen which way it faces; `stands`: but how it stands.
    SceneMaker& faceless(bool stands) { s_.tracks.back().heading_sigma = stands ? 1.5708f : kInf; return *this; }
    SceneMaker& hideLeft() { s_.lanes.left = {}; return *this; }
    SceneMaker& height(float h) { s_.tracks.back().height = h; return *this; }
    SceneMaker& lead() {
        s_.lead_id = s_.tracks.back().id;
        if (s_.ego.speed > 1) s_.headway = s_.tracks.back().x / s_.ego.speed;
        return *this;
    }
    SceneMaker& alert(AlertKind kind, AlertLevel level) {
        s_.alert.kind = kind;
        s_.alert.level = level;
        s_.alert.serial = 1;
        s_.alert.track = kind == AlertKind::LANE_DRIFT ? 0 : s_.tracks.back().id;
        return *this;
    }
    SceneMaker& braking(float accel) { s_.ego.accel = accel; return *this; }
    /// State at time `t`: road users keep their relative place, times go on.
    LiveState at(Time t) const { LiveState s = s_; s.t = t; return s; }

private:
    LiveState s_;
};

inline const std::vector<std::string>& sceneNames() {
    static const std::vector<std::string> names = {
        "motorway", "following", "bend", "bend-left", "city", "classes", "truck", "bus", "standing", "info", "caution", "critical",
        "person", "crossing", "drift", "uncertain", "no-lanes", "no-lanes-traffic", "one-line", "empty", "dense", "oncoming", "van", "faceless"};
    return names;
}

inline SceneMaker sceneNamed(const std::string& name) {
    using C = ObjClass;
    if (name == "motorway")  return SceneMaker(33).lanes(3.75f, 0, 90).outer(true, true).add(C::CAR, 52, 0, 1).lead().add(C::CAR, 24, -3.75f, 4).add(C::TRUCK, 38, 3.75f, -9);
    if (name == "following") return SceneMaker(27).lanes(3.6f, 0.0002f, 80, false, true).outer(true, false).add(C::CAR, 26, 0, -0.4f).lead();
    if (name == "bend")      return SceneMaker(22).lanes(3.5f, 0.0045f, 65, true, true).add(C::CAR, 30, 0).lead();
    if (name == "bend-left") return SceneMaker(25).lanes(3.6f, -0.0032f, 70, false, true).outer(true, false).add(C::CAR, 34, 0).lead().add(C::CAR, 15, -3.6f, 3).height(1.95f);
    if (name == "city")      return SceneMaker(11).lanes(3.2f, 0.001f, 45, false, false).outer(false, true).add(C::BUS, 17, 0, -1).lead().add(C::BICYCLE, 9, 2.6f, -6).add(C::CAR, 14, -3.4f, -21).add(C::PERSON, 21, 5.2f, -11, -1.2f);
    if (name == "classes")   return SceneMaker(14).lanes(3.4f, 0, 60).outer(true, true).add(C::CAR, 8, -3.4f).add(C::PERSON, 12, 3.6f, -14, 1.2f).add(C::BICYCLE, 16, 2.6f, -8).add(C::MOTORCYCLE, 18, -0.4f, 1).lead().add(C::BUS, 24, 3.6f, -2).add(C::TRUCK, 27, -3.6f, -1).add(C::CAR, 34, 0.2f).height(1.95f);
    if (name == "truck")     return SceneMaker(24).lanes(3.7f, 0, 60, false, true).outer(true, false).add(C::TRUCK, 19, 0, -1.2f).lead();
    if (name == "bus")       return SceneMaker(13).lanes(3.4f, 0, 45, false, true).add(C::BUS, 12, 0.1f, -0.5f).lead();
    if (name == "standing")  return SceneMaker(0).lanes(3.3f, 0, 40, false, false).outer(true, false, true).add(C::CAR, 3.8f, 0).lead().add(C::CAR, 1.5f, -3.3f).height(1.95f).add(C::CAR, 10, -3.3f);
    if (name == "info")      return SceneMaker(28).lanes(3.7f, 0, 75, false, true).outer(true, false).add(C::CAR, 17, 0, -1).lead().alert(AlertKind::TOO_CLOSE, AlertLevel::INFO);
    if (name == "caution")   return SceneMaker(26).lanes(3.7f, 0, 75, false, true).outer(true, false).add(C::CAR, 24, 0, -7).lead().alert(AlertKind::CLOSING_IN, AlertLevel::CAUTION);
    if (name == "critical")  return SceneMaker(23).lanes(3.7f, 0, 75, false, true).outer(true, false).add(C::CAR, 13, 0, -11).lead().alert(AlertKind::CLOSING_IN, AlertLevel::CRITICAL).braking(-3.5f);
    if (name == "person")    return SceneMaker(9).lanes(3.2f, 0, 35, true, false).add(C::PERSON, 13, 0.6f, -9, -1.3f).alert(AlertKind::PERSON_AHEAD, AlertLevel::CRITICAL).braking(-2);
    if (name == "crossing")  return SceneMaker(6).lanes(3.2f, 0, 30).add(C::CAR, 18, -4, -6, 7).add(C::BICYCLE, 13, 4, -6, -4).add(C::PERSON, 9, -3.4f, -6, 1.3f);
    if (name == "drift")     return SceneMaker(30).lanes(3.7f, 0, 75, false, true, 0.95f).outer(true, false).add(C::CAR, 45, 0.9f, 0).lead().alert(AlertKind::LANE_DRIFT, AlertLevel::CAUTION);
    if (name == "uncertain") return SceneMaker(24).lanes(3.7f, 0, 60).outer(true, false).add(C::CAR, 28, 0, 0, 0, false).lead().add(C::TRUCK, 44, -3.7f, 0, 0, false).add(C::CAR, 14, -3.7f, 2);
    if (name == "no-lanes")  return SceneMaker(14);
    if (name == "no-lanes-traffic") return SceneMaker(12).add(C::CAR, 16, 0.2f, -0.5f).lead().add(C::CAR, 11, -3.4f, -24).add(C::PERSON, 14, 4.8f, -12, 0.8f);
    if (name == "one-line")  { SceneMaker m = SceneMaker(20).lanes(3.5f, 0, 50, false, true); return m.hideLeft().add(C::CAR, 32, 0).lead(); }
    if (name == "dense") {
        SceneMaker m = SceneMaker(8).lanes(3.5f, 0, 60, false, false).outer(true, true);
        for (int i = 0; i < 24; ++i) {
            m.add(i % 7 == 3 ? C::TRUCK : i % 5 == 4 ? C::BUS : i % 11 == 9 ? C::MOTORCYCLE : C::CAR, 5.0f + 14.0f * static_cast<float>(i / 3), 3.5f * static_cast<float>(i % 3 - 1));
            if (i == 1) m.lead();
        }
        return m;
    }
    if (name == "oncoming")  return SceneMaker(24).lanes(3.5f, -0.001f, 70, false, true).add(C::CAR, 40, 0).lead().add(C::CAR, 22, -3.5f, -48).add(C::TRUCK, 48, -3.5f, -46);
    // At night: nobody can tell front from rear, of some not even how they stand.
    if (name == "faceless")  return SceneMaker(14).lanes(3.4f, 0, 60).outer(true, true).add(C::CAR, 20, 0).lead().faceless(true).add(C::CAR, 9, -3.4f, -14).faceless(true).add(C::TRUCK, 30, -3.6f, -25).faceless(true)
                                        .add(C::CAR, 34, 3.4f).faceless(false).add(C::MOTORCYCLE, 11, 2.8f).faceless(true).add(C::CAR, 46, -3.4f, -26).faceless(false);
    if (name == "van")       return SceneMaker(15).lanes(3.4f, 0, 50, false, true).add(C::CAR, 9, 0, 0).height(1.95f).lead();
    return SceneMaker(0);
}

} // namespace miles::view

#endif // MILES_TOOLS_VIEW_SCENES_HPP
