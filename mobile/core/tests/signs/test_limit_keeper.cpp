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
    /// The same at another place further on.
    void passNext(const std::vector<PassedSign>& signs) {
        drive(40);
        pass(signs);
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

PassedSign town(int kmh, float right = 5, float height = 2.0f) {
    PassedSign s = sign(kmh, right, height);
    s.town = true;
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

/// Board at road works with a round sign printed on every lane. The line of the lane below it is read like an arrow.
void lanes() {
    Way w;
    w.pass({sign(100)});
    w.pass({sign(60, 4.0f, 2.2f, PLATE_OTHERS), sign(80, 4.4f, 2.0f, PLATE_OTHERS)});
    CHECK(w.now.kmh == 100);
    w.pass({sign(-1, 4.0f, 2.2f, PLATE_OTHERS)});
    CHECK(w.now.kmh == 100);
    w.pass({sign(60, 4.0f, 2.2f, PLATE_OTHERS), sign(80, 7.0f)});      // and the real one behind it
    CHECK(w.now.kmh == 80);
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
    w.pass({sign(5, 4)});                              // the letter S in a ring of lamps
    CHECK(w.now.kmh == 50);
    w.pass({sign(20, 4)});                             // 100 is five times that
    CHECK(w.now.kmh == 50);
    w.pass({sign(30, 4)});                             // too fast, but it is meant
    CHECK(w.now.kmh == 30);
    w.car.speed = 12;
    w.pass({sign(5, 4)});                              // a yard, and we are far too fast there
    CHECK(w.now.kmh == 5);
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

void towns() {
    Way w;
    w.car.speed = 14;
    w.passNext({sign(70)});
    w.passNext({town(50)});
    CHECK(w.now.kmh == 50 && w.now.source == SignSource::CAMERA && !w.now.wet_only);
    NEAR(w.now.distance, 18, 0.1);
    w.passNext({sign(30)});
    w.passNext({town(-1)});
    CHECK(w.now.kmh == -1 && w.now.source == SignSource::CAMERA);
    w.passNext({town(50)});
    w.passNext({town(-1, -5)});                    // the back of the sign for those who arrive
    CHECK(w.now.kmh == -1);
    w.passNext({town(50), town(-1, -5)});          // from one town into the next
    CHECK(w.now.kmh == 50);
    w.passNext({town(-1, -5), town(50)});
    CHECK(w.now.kmh == 50);
    w.passNext({sign(70)});
    PassedSign half_hidden = town(50);
    half_hidden.sure = false;
    w.passNext({half_hidden, town(50, -5)});       // on both sides, the left one is easier to read
    CHECK(w.now.kmh == 50);
    w.drive(20, 1.2f);
    CHECK(w.now.kmh == 0);
}

/// What stands on the same post or right behind the town sign counts more.
void townAndLimit() {
    for (const int kmh : {30, 70}) {                   // "Zone 30" is read as 30
        Way w;
        w.passNext({town(50), sign(kmh, 5, 1.4f)});
        CHECK(w.now.kmh == kmh);
        w.passNext({sign(100)});
        w.passNext({town(50), sign(kmh, -5)});
        CHECK(w.now.kmh == kmh);
        w.passNext({town(50)});
        w.passNext({sign(kmh)});
        CHECK(w.now.kmh == kmh);
        w.passNext({town(-1, -5), sign(kmh)});
        CHECK(w.now.kmh == kmh);
        w.car.speed = 1.9f * static_cast<float>(kmh) / 3.6f;
        w.drive(1000);
        CHECK(w.now.kmh == kmh);                       // the rule for towns is not for it
    }
    Way w;
    w.passNext({sign(70)});
    w.passNext({town(50), sign(-1)});              // the end of the 70
    CHECK(w.now.kmh == 50);
    w.passNext({town(-1), sign(-1)});
    CHECK(w.now.kmh == -1);
    w.passNext({town(50), sign(80, 5, 1.4f, PLATE_WET)});
    CHECK(w.now.kmh == 50 && !w.now.wet_only);
    w.passNext({town(50), sign(30, 5, 1.4f, PLATE_WET)});
    CHECK(w.now.kmh == 30 && w.now.wet_only);
    w.passNext({town(50), sign(30, 5, 1.4f, PLATE_TIME)}); // 30 at night, 50 at day: we do not know
    CHECK(w.now.kmh == 0);
    w.passNext({town(50), sign(30, 5, 1.4f, PLATE_OTHERS)});
    CHECK(w.now.kmh == 50);
    w.passNext({town(50), sign(70, 5, 0.9f)});     // on a short post
    CHECK(w.now.kmh == 70);
    w.passNext({town(50), sign(30, 9, 0.9f)});     // a sticker on a parked lorry
    CHECK(w.now.kmh == 50);
    w.passNext({town(50), sign(30, 7, 0.9f)});     // or on the post? Few pictures, places are not exact
    CHECK(w.now.kmh == 0);
    for (const Plate plate : {PLATE_NONE, PLATE_WET, PLATE_COUNT}) {        // the sign or its plate is hard to read
        PassedSign poor = sign(30, 5, 1.4f, plate == PLATE_COUNT ? PLATE_NONE : plate);
        (plate == PLATE_COUNT ? poor.sure : poor.plate_sure) = false;
        w.passNext({sign(70)});
        w.passNext({town(50), poor});
        CHECK(w.now.kmh == 0);
        w.passNext({sign(50)});
        w.passNext({town(-1), poor});
        CHECK(w.now.kmh == 0);
    }
}

/// A higher limit in front of the town sign ends there, one that may hang on its post does not.
void limitBeforeTown() {
    const auto shown = [](int kmh, double before) {
        Way w;
        PassedSign s = sign(kmh);
        s.driven = w.car.driven;
        w.now = w.keeper.update(w.car, {s});
        w.drive(before);
        w.pass({town(50)});
        return w.now.kmh;
    };
    for (const double before : {12.0, 14.0, 30.0}) {
        CHECK(shown(70, before) == 50);
        CHECK(shown(100, before) == 50);
    }
    CHECK(shown(70, 6) == 70);
    CHECK(shown(30, 12) == 30);                        // meant for the town, nobody puts up a limit for 12 m
}

void noTown() {
    Way w;
    w.pass({sign(70)});
    PassedSign hint = town(50);
    hint.sure = false;
    w.pass({hint});
    w.pass({hint, sign(30, 5, 1.4f, PLATE_OTHERS)});
    w.pass({town(50, 5, 5.5f)});                       // on a gantry
    w.pass({town(50, 5, 0.6f)});
    w.pass({town(50, 0.5f, 2)});                       // on a vehicle ahead
    w.pass({town(50, 14)});                            // at another road
    w.pass({town(50, -12)});
    w.pass({town(50, -5)});                            // only on the left: of a road that branches off
    CHECK(w.now.kmh == 70);
    w.pass({sign(120)});
    w.car.speed = 125 / 3.6f;                          // a motorway
    w.pass({town(50)});
    w.pass({town(-1)});
    CHECK(w.now.kmh == 120);
    w.car.speed = 95 / 3.6f;                           // late with the brakes
    w.pass({town(50)});
    CHECK(w.now.kmh == 50);
}

/// The end of a town often stands only on the left of a wide road, the entry never does.
void endFarLeft() {
    for (const float right : {-9.0f, -12.0f, -15.0f}) {
        Way w;
        w.pass({town(50)});
        w.passNext({town(-1, right)});
        CHECK(w.now.kmh == -1);
        w.passNext({sign(70)});
        PassedSign hint = town(50);
        hint.sure = false;
        w.passNext({hint, town(50, right)});
        w.passNext({sign(-1, right)});                 // a round one so far away is for another road
        CHECK(w.now.kmh == 70);
    }
    Way w;
    w.pass({town(50)});
    w.passNext({town(-1, -18)});
    w.passNext({town(-1, 12)});
    CHECK(w.now.kmh == 50);
}

/// Shaky pictures can make two signs out of one, some metres apart.
void sameTownSignTwice() {
    for (const int kmh : {50, -1}) {
        Way w;
        w.pass({town(kmh), sign(70)});
        w.pass({town(kmh)});
        CHECK(w.now.kmh == 70);
        w.drive(100);
        w.pass({town(kmh)});
        CHECK(w.now.kmh == kmh);
        w.drive(12, 1.5f);                             // into another road with a sign of its own
        CHECK(w.now.kmh == 0);
        w.pass({town(kmh)});
        CHECK(w.now.kmh == kmh);
    }
}

/// A board that was hardly readable must not hurry the decision about the signs behind it.
void poorBoardBeforeSigns() {
    Way w;
    w.pass({sign(80)});
    const auto pass = [&](PassedSign s, double then) {
        s.driven = w.car.driven;
        w.now = w.keeper.update(w.car, {s});
        w.drive(then);
    };
    PassedSign hint = town(50);
    hint.sure = false;
    pass(hint, 14);
    pass(sign(70, 4), 4);
    pass(sign(60, -4), 18);
    CHECK(w.now.kmh == 0);                             // two answers at one place, as without the board
}

/// The end of the town was missed: the 50 must not stay for five kilometres.
void outlivedTown() {
    Way w;
    w.pass({town(50)});
    w.car.speed = 80 / 3.6f;
    w.drive(1000);
    CHECK(w.now.kmh == 50);
    w.car.speed = 90 / 3.6f;
    w.drive(200);
    CHECK(w.now.kmh == 50);
    w.drive(120);
    CHECK(w.now.kmh == 0 && w.now.source == SignSource::NONE);
    w.car.speed = 45 / 3.6f;
    w.pass({sign(50)});
    w.car.speed = 90 / 3.6f;
    w.drive(1000);
    CHECK(w.now.kmh == 50);                            // a round 50 may stand on a road where this happens
}

} // namespace

int main() {
    beginsAndEnds();
    confirmation();
    turns();
    wideRamps();
    outlived();
    plates();
    lanes();
    places();
    gantries();
    startAgain();
    towns();
    townAndLimit();
    limitBeforeTown();
    noTown();
    endFarLeft();
    sameTownSignTwice();
    poorBoardBeforeSigns();
    outlivedTown();
    return REPORT();
}
