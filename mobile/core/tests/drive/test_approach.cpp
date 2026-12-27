/// Tracker and warnings together: from the boxes of the detector to the alert.
#include "check.hpp"
#include "miles/warnings.hpp"
#include "vision/scene.hpp"
#include <functional>

using namespace miles;

namespace {

constexpr float kTowns = 30 / 3.6f, kTown = 50 / 3.6f, kCountry = 90 / 3.6f, kMotorway = 144 / 3.6f;
constexpr int   kSeeds = 10;

struct Approach {
    float       speed = kCountry;                       ///< Own one, the other stands [m/s]
    scene::Body body;
    float       dt = 0.1f;                              ///< Between two pictures [s]
    /// Height of what the wheels stand on over the plane of our own wheels, seen from the distance x [m].
    std::function<float(float)> above = [](float) { return 0.0f; };
};

struct Heard { float caution = -1, critical = -1; };    ///< Time to contact when the alert began, -1 = never [s]

/// Drives until contact without braking.
Heard drive(const Approach& a, AlertKind kind, unsigned seed) {
    scene::Run r(a.speed);
    r.camera.noise = 1;
    r.camera.random.seed(seed);
    r.bodies = {a.body};
    r.bodies[0].ahead = std::min(8 * a.speed, 230.0f);
    r.bodies[0].speed = -a.speed;
    Warner warner;
    Heard out;
    while (r.bodies[0].ahead > 1) {
        const float x = r.bodies[0].ahead + r.camera.car.lens_to_bumper;
        r.camera.true_pitch_error = a.above(x) / x;
        r.step([](size_t, Detection&) { return false; }, a.dt);
        for (float later = 0; later < a.dt - 0.01f; later += 0.05f) {      // the display asks more often
            LiveState s;
            s.t = r.t + static_cast<Time>(later);
            s.ego = r.ego;
            s.pose = r.camera.pose;
            s.tracks = r.tracker.tracks(r.t);
            s.lead_id = r.tracker.leadId();
            for (Track& o : s.tracks) { o.x += o.vx * later; o.ttc -= later; o.unseen += later; }
            warner.update(s);
            const float left = std::max(0.0f, r.bodies[0].ahead / a.speed - later);
            if (s.alert.kind != kind) continue;
            if (s.alert.level == AlertLevel::CAUTION && out.caution < 0) out.caution = left;
            if (s.alert.level == AlertLevel::CRITICAL && out.critical < 0) out.critical = left;
        }
    }
    return out;
}

/// The alert must come at least `early` seconds before contact, every time.
void warns(const char* name, const Approach& a, AlertKind kind, float early) {
    float worst = kInf;
    for (int seed = 1; seed <= kSeeds; ++seed) {
        const Heard h = drive(a, kind, static_cast<unsigned>(seed));
        worst = std::min(worst, std::max(h.caution, h.critical));
    }
    if (!(worst >= early)) std::printf("%s at %.0f km/h, %.0f pictures/s: %.1f s before contact\n", name, a.speed * 3.6f, 1 / a.dt, worst);
    CHECK(worst >= early);
}

void silent(const char* name, const Approach& a, AlertKind kind) {
    int told = 0;
    for (int seed = 1; seed <= kSeeds; ++seed) {
        const Heard h = drive(a, kind, static_cast<unsigned>(seed));
        told += h.caution >= 0 || h.critical >= 0;
    }
    if (told > 0) std::printf("%s at %.0f km/h: alert in %d of %d\n", name, a.speed * 3.6f, told, kSeeds);
    CHECK(told == 0);
}

scene::Body somebody(float height) {
    scene::Body b;
    b.cls = ObjClass::PERSON;
    b.width = 0.3f * height;
    b.height = height;
    b.length = 0.3f;
    b.round = 0;
    return b;
}
scene::Body truck() {
    scene::Body b;
    b.cls = ObjClass::TRUCK;
    b.width = 2.5f;
    b.height = 3.6f;
    b.length = 10;
    return b;
}
scene::Body motorcycle() {
    scene::Body b;
    b.cls = ObjClass::MOTORCYCLE;
    b.width = 0.8f;
    b.height = 1.55f;
    b.length = 2.1f;
    b.round = 0;
    return b;
}

void peopleOfEverySize() {
    for (const float height : {0.95f, 1.0f, 1.1f, 1.25f, 1.5f, 1.75f, 1.95f}) {
        Approach a;
        a.body = somebody(height);
        a.speed = kTowns; warns("person", a, AlertKind::PERSON_AHEAD, 1.4f);
        a.speed = kTown;  warns("person", a, AlertKind::PERSON_AHEAD, 1.8f);
    }
}

/// Dips and hilltops as country roads have them, and slopes that begin before the queue.
/// With the same noise on a flat road the worst case is 2.9 s.
void hillyRoads() {
    for (const float radius : {5000.0f, 3000.0f, 2000.0f, -5000.0f, -3000.0f, -2000.0f}) {
        Approach a;
        a.above = [radius](float x) { return x * x / (2 * radius); };
        warns("queue in a dip or behind a hilltop", a, AlertKind::CLOSING_IN, 2.4f);
        a.speed = kTown;
        warns("queue in a dip or behind a hilltop", a, AlertKind::CLOSING_IN, 1.8f);
    }
    for (const float slope : {0.03f, -0.03f}) for (const float from : {30.0f, 60.0f}) {
        Approach a;
        a.above = [slope, from](float x) { return x > from ? slope * from : 0.0f; };       // later we are on it ourselves
        warns("queue behind the beginning of a slope", a, AlertKind::CLOSING_IN, 2.4f);
    }
}

/// The slower the pictures come, the less is known about speed, and yet it is enough.
void quickApproach() {
    for (const float dt : {0.1f, 0.2f}) for (const float speed : {72 / 3.6f, 119 / 3.6f, kMotorway}) {
        Approach a;
        a.dt = dt;
        a.speed = speed;
        warns("car", a, AlertKind::CLOSING_IN, 1.5f);
        a.body = truck();
        warns("truck", a, AlertKind::CLOSING_IN, 1.5f);
        a.body = motorcycle();
        warns("motorcycle", a, AlertKind::CLOSING_IN, 1.5f);
    }
}

/// Signs and bridges over the road are now and then taken for vehicles, dolls and dogs for people.
void nothingInTheWay() {
    for (const float speed : {kTown, kCountry, kMotorway}) for (const float height : {4.5f, 5.5f}) {
        Approach a;
        a.speed = speed;
        a.above = [height](float) { return height; };
        a.body.length = 0.2f;
        a.body.round = 0;
        silent("sign over the road", a, AlertKind::CLOSING_IN);
        a.body.width = 6;
        a.body.height = 2;
        a.body.cls = ObjClass::TRUCK;
        silent("board over the road", a, AlertKind::CLOSING_IN);
    }
    Approach a;
    a.speed = kTown;
    a.body = somebody(0.4f);
    silent("something small", a, AlertKind::PERSON_AHEAD);
    a.body = somebody(1.2f);
    a.above = [](float) { return 3.5f; };
    silent("person on a poster", a, AlertKind::PERSON_AHEAD);
}

} // namespace

int main() {
    peopleOfEverySize();
    hillyRoads();
    quickApproach();
    nothingInTheWay();
    return REPORT();
}
