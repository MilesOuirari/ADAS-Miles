#include "check.hpp"
#include "miles/road.hpp"

using namespace miles;

int main() {
    RoadView r;
    r.cam = {1164, 874, 910, 910, 581.5f, 436.5f};
    r.pose.height = 1.22f;
    float u, v, x, y;
    // Level camera: horizon in the middle, 10 m ahead at fy * h / x below it.
    CHECK(r.toPixel(10, 0, 0, u, v));
    NEAR(u, 581.5, 1e-3); NEAR(v, 436.5 + 910 * 0.122, 1e-2);
    CHECK(r.toPixel(10, 1, 0, u, v)); NEAR(u, 581.5 + 91, 1e-2);        // right in the car = right in the picture
    CHECK(!r.toPixel(-5, 0, 0, u, v));
    CHECK(!r.toRoad(500, 400, x, y));                                  // sky
    r.pose.pitch = 0.063f;                                             // 3.6 degrees down: horizon moves up
    NEAR(r.horizon(581.5f), 436.5 - 910 * std::tan(0.063), 0.1);
    r.pose.yaw = 0.05f;
    CHECK(r.toPixel(1000, 0, 0, u, v)); CHECK(u < 581.5f);             // looking right: straight ahead is left
    r.pose.roll = 0.04f;
    CHECK(r.horizon(1100) < r.horizon(100));                           // clockwise: horizon rises to the right
    r.pitch_offset = 0.01f;
    for (float px : {4.0f, 12.0f, 60.0f}) for (float py : {-4.0f, 0.0f, 3.0f}) {
        CHECK(r.toPixel(px, py, 0, u, v));
        CHECK(v > r.horizon(u));
        CHECK(r.toRoad(u, v, x, y));
        NEAR(x, px, px * 1e-2); NEAR(y, py, 2e-2 * px);
    }
    CHECK(r.toPixel(1e6f, 2e5f, 0, u, v)); NEAR(v, r.horizon(u), 0.5);
    return REPORT();
}
