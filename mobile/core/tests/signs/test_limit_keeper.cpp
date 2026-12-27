#include "check.hpp"
#include "../../src/signs/limit_keeper.hpp"

using namespace miles;

namespace {

/// A car on a straight road that passes signs at given places.
struct Way {
    LimitKeeper keeper;
    Spot        car;
    SpeedLimit  now;
    void drive(double metres, float turn = 0) {
        const int n = static_cast<int>(metres / 2);
        for (int i = 0; i < n; ++i) {
            car.driven += 2;
            car.heading += turn / static_cast<float>(n);
            now = keeper.update(car, {});
        }
    }
    void pass(std::vector<PassedSign> signs) {
        for (PassedSign& s : signs) s.driven = car.driven;
        now = keeper.update(car, signs);
        drive(18);
    }
};

PassedSign sign(int kmh, float right = 4, float height = 2.4f, Plate plate = PLATE_NONE, bool sure = true) {
    PassedSign s;
    s.kmh = kmh;
    s.confidence = 0.9f;
    s.right = right;
    s.height = height;
    s.plate = plate;
    s.plate_sure = sure;
    return s;
}

void beginsAndEnds() {
    Way w;
    w.drive(20);
    CHECK(w.now.kmh == 0 && w.now.source == SignSource::NONE);
    w.pass({sign(50)});
    CHECK(w.now.kmh == 50 && w.now.source == SignSource::CAMERA && !w.now.wet_only);
    NEAR(w.now.confidence, 0.9, 1e-5);
    NEAR(w.now.distance, 18, 0.1);
    w.pass({sign(30)});
    CHECK(w.now.kmh == 30);
    w.pass({sign(-1)});
    CHECK(w.now.kmh == -1 && w.now.source == SignSource::CAMERA);
    w.drive(4900);
    CHECK(w.now.kmh == -1);
    w.drive(200);
    CHECK(w.now.kmh == 0 && w.now.source == SignSource::NONE);
}

void confirmation() {
    Way w;
    w.pass({sign(80)});
    w.drive(4000);
    w.pass({sign(80)});
    w.drive(4000);
    CHECK(w.now.kmh == 80);
    NEAR(w.now.distance, 4018, 0.5);
}

void turns() {
    Way w;
    w.pass({sign(50)});
    w.drive(20, 0.9f);                       // 52 degrees: a bend
    CHECK(w.now.kmh == 50);
    w.drive(200);
    w.drive(20, -1.2f);                      // 69 degrees: a junction
    CHECK(w.now.kmh == 0);
    w.pass({sign(30)});
    CHECK(w.now.kmh == 30);
    w.drive(600, 2.5f);                      // a long bend, radius 240 m
    CHECK(w.now.kmh == 30);
    w.drive(30, 1.6f);
    CHECK(w.now.kmh == 0);
}

/// The ramp to the next motorway: its limit ends where the driver speeds up behind it.
void wideRamps() {
    for (const float radius : {100.0f, 150.0f, 200.0f, 270.0f}) {
        for (const float turn : {1.57f, 4.7f}) {
            Way w;
            w.car.speed = 60 / 3.6f;
            w.pass({sign(60)});
            w.drive(static_cast<double>(radius * turn), turn);
            CHECK(w.now.kmh == 60);                    // it may as well be a bend of a country road
            w.drive(200);
            w.car.speed = 74 / 3.6f;
            w.drive(4);
            CHECK(w.now.kmh == 60);                    // somebody in a hurry
            w.car.speed = 80 / 3.6f;
            w.drive(4);
            CHECK(w.now.kmh == 0);
            w.pass({sign(100)});
            w.car.speed = 130 / 3.6f;
            w.drive(200);
            CHECK(w.now.kmh == 100);                   // the turn belongs to the past
        }
    }
    Way w;                                             // first the bend, then the sign
    w.drive(200, 1.6f);
    w.pass({sign(60)});
    w.car.speed = 90 / 3.6f;
    w.drive(500);
    CHECK(w.now.kmh == 60);
    w.drive(400, 0.9f);                                // turns less than a ramp
    CHECK(w.now.kmh == 60);
    w.car.speed = 65 / 3.6f;
    w.pass({sign(50)});
    w.drive(300, 1.5f);                                // a winding road through a town
    w.drive(1000);
    CHECK(w.now.kmh == 50);
}

/// Behind a town whose end sign we cannot read, everybody drives far more than the last limit.
void outlived() {
    Way w;
    w.pass({sign(30)});
    w.car.speed = 55 / 3.6f;                           // too fast, but that happens
    w.drive(2000);
    CHECK(w.now.kmh == 30);
    w.car.speed = 95 / 3.6f;
    w.drive(200);
    CHECK(w.now.kmh == 30);
    w.car.speed = 40 / 3.6f;
    w.drive(20);
    w.car.speed = 95 / 3.6f;
    w.drive(200);
    CHECK(w.now.kmh == 30);
    w.drive(120);
    CHECK(w.now.kmh == 0);
    w.pass({sign(-1)});
    w.drive(1000);
    CHECK(w.now.kmh == -1);
    w.pass({sign(120)});
    w.car.speed = 180 / 3.6f;
    w.drive(4000);
    CHECK(w.now.kmh == 120);
}

void plates() {
    Way w;
    w.pass({sign(120)});
    w.pass({sign(80, 4, 2.4f, PLATE_WET)});
    CHECK(w.now.kmh == 80 && w.now.wet_only);
    w.pass({sign(60)});
    CHECK(w.now.kmh == 60 && !w.now.wet_only);
    w.pass({sign(80, 4, 2.4f, PLATE_WET)});            // 60 stays the lower one
    CHECK(w.now.kmh == 60 && !w.now.wet_only);
    w.pass({sign(40, 4, 2.4f, PLATE_OTHERS)});         // for lorries
    CHECK(w.now.kmh == 60);
    w.pass({sign(80, 4, 2.4f, PLATE_TIME)});
    CHECK(w.now.kmh == 60);
    w.pass({sign(30, 4, 2.4f, PLATE_TIME)});           // may apply now or not
    CHECK(w.now.kmh == 0);
    w.pass({sign(100, 4, 3.0f), sign(80, 4, 2.3f, PLATE_WET)});
    CHECK(w.now.kmh == 100 && !w.now.wet_only);
    w.pass({sign(70, 4, 2.4f, PLATE_WET, false)});     // plate not readable
    CHECK(w.now.kmh == 100);
}

void places() {
    Way w;
    w.pass({sign(60, 4), sign(60, -4)});               // both sides of our road
    CHECK(w.now.kmh == 60);
    w.pass({sign(40, 6), sign(40, 12)});               // both sides of the exit lane
    CHECK(w.now.kmh == 60);
    PassedSign hint = sign(40, 12);
    hint.sure = false;
    w.pass({sign(40, 6), hint});                       // the other one could hardly be read
    CHECK(w.now.kmh == 60);
    hint.right = 4;
    w.pass({hint});                                    // never a limit by itself
    CHECK(w.now.kmh == 60);
    PassedSign first = sign(40, 6);
    first.driven = w.car.driven;
    w.now = w.keeper.update(w.car, {first});
    w.drive(10);
    w.pass({sign(40, 12)});                            // the other one stands a little further
    CHECK(w.now.kmh == 60);
    w.pass({sign(70, 4), sign(70, 8, 0.9f)});          // a sticker at the roadside takes nothing away
    CHECK(w.now.kmh == 70);
    w.pass({sign(60)});
    w.pass({sign(30, 14)});
    CHECK(w.now.kmh == 60);
    w.pass({sign(30, -12)});
    CHECK(w.now.kmh == 60);
    w.pass({sign(80, 3.6f, 0.8f)});                    // sticker on a lorry
    CHECK(w.now.kmh == 60);
    w.pass({sign(80, 0.3f, 1.9f)});                    // on a vehicle ahead
    CHECK(w.now.kmh == 60);
    w.car.speed = 28;
    w.pass({sign(30, 7)});                             // for the exit: nobody passes a 30 with 100
    CHECK(w.now.kmh == 60);
    w.pass({sign(50, 7)});
    CHECK(w.now.kmh == 50);
    w.pass({sign(80, 4), sign(30, 5)});                // two answers
    CHECK(w.now.kmh == 0);
}

void gantries() {
    Way w;
    w.pass({sign(100, -3.7f, 5.8f), sign(100, 0.2f, 5.8f), sign(100, 3.8f, 5.8f)});
    CHECK(w.now.kmh == 100);
    w.pass({sign(80, -3.7f, 5.8f), sign(120, 0.2f, 5.8f), sign(60, 3.8f, 5.8f)});    // one for every lane
    CHECK(w.now.kmh == 120);
    w.pass({sign(80, -3.2f, 5.8f), sign(60, 3.0f, 5.8f)});
    CHECK(w.now.kmh == 120);
    w.pass({sign(80, -3.2f, 5.8f), sign(80, 3.0f, 5.8f)});
    CHECK(w.now.kmh == 80);
}

void startAgain() {
    Way w;
    w.pass({sign(50)});
    w.keeper.reset();
    w.drive(4);
    CHECK(w.now.kmh == 0);
}

} // namespace

int main() {
    beginsAndEnds();
    confirmation();
    turns();
    wideRamps();
    outlived();
    plates();
    places();
    gantries();
    startAgain();
    return REPORT();
}
