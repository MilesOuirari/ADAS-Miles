/**
 * @file test_road.cpp
 * @brief Unit tests for the road generator and road-coordinate helpers.
 */

#include "world/RoadMath.hpp"
#include "world/RoadModel.hpp"
#include <cmath>
#include <iostream>

static int tests_passed = 0;
static int tests_total  = 0;

#define TEST(name) \
    do { tests_total++; std::cout << "  [TEST] " << name << "... "; } while(0)
#define PASS() \
    do { tests_passed++; std::cout << "PASS" << std::endl; } while(0)
#define ASSERT_TRUE(expr) \
    do { if (!(expr)) { std::cout << "FAIL: " #expr << std::endl; return; } } while(0)
#define ASSERT_NEAR(a, b, eps) \
    do { if (std::fabs((a) - (b)) > (eps)) { std::cout << "FAIL: " #a " = " << (a) << ", expected " << (b) << std::endl; return; } } while(0)

using namespace adas;

void test_straight_road() {
    TEST("Zero curve intensity gives a straight road");
    RoadModel road;
    road.reset(0.0f, 7);
    road.update(500.0f);
    const PlanePose p = roadToPlane(road.geometry(), 600.0f, 1.75f);
    ASSERT_NEAR(p.x, 1.75f, 1e-3f);
    ASSERT_NEAR(p.y, 600.0f, 0.05f);
    ASSERT_NEAR(p.heading, 0.0f, 1e-5f);
    PASS();
}

void test_window_follows_ego() {
    TEST("Window covers the ego's surroundings wherever it is");
    RoadModel road;
    road.reset(0.12f, 3);
    for (float32 s = 0.0f; s < 5000.0f; s += 0.6f) {
        road.update(s);
        const auto& g = road.geometry();
        ASSERT_TRUE(g.count == kMaxRoadSamples);
        ASSERT_TRUE(g.samples[0].s <= s - RoadModel::kBehind + kRoadSampleStep);
        ASSERT_TRUE(g.samples[g.count - 1].s >= s + 400.0f);
    }
    PASS();
}

void test_curved_road_is_consistent() {
    TEST("Curved road: unit speed, smooth heading, bounded curvature");
    RoadModel road;
    road.reset(0.12f, 3);
    road.update(900.0f);
    const auto& g = road.geometry();
    float32 max_curvature = 0.0f;
    for (size_t i = 1; i < g.count; ++i) {
        const auto& a = g.samples[i - 1];
        const auto& b = g.samples[i];
        ASSERT_NEAR(b.s - a.s, kRoadSampleStep, 1e-3f);
        ASSERT_NEAR(std::hypot(b.x - a.x, b.y - a.y), kRoadSampleStep, 1e-2f);
        ASSERT_NEAR(b.heading - a.heading, 0.5f * (a.curvature + b.curvature) * kRoadSampleStep, 1e-4f);
        max_curvature = std::max(max_curvature, std::fabs(b.curvature));
    }
    ASSERT_TRUE(max_curvature > 0.0005f);
    ASSERT_TRUE(max_curvature <= 0.02f * 0.12f);
    PASS();
}

void test_moving_the_window_changes_nothing() {
    TEST("A point keeps its position while the window moves over it");
    RoadModel road;
    road.reset(0.12f, 5);
    road.update(100.0f);
    const PlanePose before = roadToPlane(road.geometry(), 333.0f, -5.25f);
    for (float32 s = 100.0f; s < 420.0f; s += 0.5f) road.update(s);
    const PlanePose after = roadToPlane(road.geometry(), 333.0f, -5.25f);
    ASSERT_NEAR(before.x, after.x, 1e-3f);
    ASSERT_NEAR(before.y, after.y, 1e-3f);
    PASS();
}

void test_positive_d_is_right() {
    TEST("Positive d is to the right of the driving direction, also in bends");
    RoadModel road;
    road.reset(0.12f, 3);
    road.update(900.0f);
    const PlanePose c = roadToPlane(road.geometry(), 1000.0f, 0.0f);
    const PlanePose r = roadToPlane(road.geometry(), 1000.0f, 3.0f);
    const float32 fx = std::sin(c.heading), fy = std::cos(c.heading);
    const float32 dx = r.x - c.x, dy = r.y - c.y;
    ASSERT_NEAR(fx * dx + fy * dy, 0.0f, 1e-3f);   // perpendicular
    ASSERT_NEAR(fy * dx - fx * dy, 3.0f, 1e-3f);   // clockwise side
    PASS();
}

void test_lane_lookup() {
    TEST("nearestLane and laneCenter agree");
    for (int lane = 0; lane < kNumLanes; ++lane) {
        ASSERT_TRUE(nearestLane(laneCenter(lane)) == lane);
        ASSERT_TRUE(nearestLane(laneCenter(lane) + 1.7f) == lane);
        ASSERT_TRUE(nearestLane(laneCenter(lane) - 1.7f) == lane);
    }
    ASSERT_TRUE(nearestLane(-50.0f) == 0);
    ASSERT_TRUE(nearestLane(50.0f) == kNumLanes - 1);
    ASSERT_NEAR(laneCenter(kRampLane), kRampLaneCenter, 1e-6f);
    PASS();
}

int main() {
    std::cout << "═══ Road Unit Tests ═══" << std::endl;
    test_straight_road();
    test_window_follows_ego();
    test_curved_road_is_consistent();
    test_moving_the_window_changes_nothing();
    test_positive_d_is_right();
    test_lane_lookup();
    std::cout << "\n" << tests_passed << "/" << tests_total << " tests passed." << std::endl;
    return (tests_passed == tests_total) ? 0 : 1;
}
