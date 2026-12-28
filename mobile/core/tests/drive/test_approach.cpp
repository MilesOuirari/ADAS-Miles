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

/// What the driver sees `later` seconds after the last picture.
Alert display(const scene::Run& r, Warner& warner, float later) {
    LiveState s;
    s.t = r.t + static_cast<Time>(later);
    s.ego = r.ego;
    s.pose = r.camera.pose;
    s.tracks = r.tracker.tracks(r.t);
    s.lead_id = r.tracker.leadId();
    for (Track& o : s.tracks) { o.x += o.vx * later; o.ttc -= later; o.unseen += later; }
    warner.update(s);
    return s.alert;
}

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
            const Alert alert = display(r, warner, later);
            const float left = std::max(0.0f, r.bodies[0].ahead / a.speed - later);
            if (alert.kind != kind) continue;
            if (alert.level == AlertLevel::CAUTION && out.caution < 0) out.caution = left;
            if (alert.level == AlertLevel::CRITICAL && out.critical < 0) out.critical = left;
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

/// What the detector makes of the car `i` at the time `t`; false = nothing.
using Look = std::function<bool(size_t i, float t, Detection& d, std::mt19937& random)>;

float between(float a, float b, std::mt19937& random) { return std::uniform_real_distribution<float>(a, b)(random); }

/// Everybody drives as fast as we do and the detector sees badly. A box that grows for a second or
/// two looks like an approach, so a few of the runs may have an alert, but at most `most`.
void calm(const char* name, float speed, const std::vector<scene::Body>& cars, const Look& look, float seconds, int most) {
    constexpr int kRuns = 40;
    for (const float dt : {0.1f, 0.2f}) {
        int told = 0;
        for (unsigned seed = 1; seed <= kRuns; ++seed) {
            scene::Run r(speed);
            r.camera.noise = 0.7f;
            r.camera.random.seed(seed);
            r.bodies = cars;
            std::mt19937 random(seed);
            Warner warner;
            bool alert = false;
            for (float t = 0; t < seconds; t += dt) {
                r.step([&](size_t i, Detection& d) { return !look(i, t, d, random); }, dt);
                for (float later = 0; later < dt - 0.01f; later += 0.05f) alert |= display(r, warner, later).kind == AlertKind::CLOSING_IN;
            }
            told += alert;
        }
        if (told > most) std::printf("%s, %.0f pictures/s: alert in %d of %d\n", name, 1 / dt, told, kRuns);
        CHECK(told <= most);
    }
}

/// Found on real drives: in the dark the box changes without anybody moving.
void unsteadyBoxes() {
    scene::Body lead, beside;
    beside.right = 3.2f;
    // One rear lamp, the lower half and the whole car in turns.
    const Look lamps = [](size_t, float t, Detection& d, std::mt19937& random) {
        const Box b = d.box;
        const float w = b.width(), h = b.height(), phase = std::fmod(t, 3.0f);
        if (t < 2) return true;
        if (phase < 1.2f) {
            const float from = between(0, 1, random) < 0.5f ? b.x0 : b.x1 - 0.35f * w;
            d.box = {from, b.y0 + 0.2f * h, from + 0.35f * w, b.y1};
            d.score = between(0.2f, 0.42f, random);
            return between(0, 1, random) < 0.7f;
        }
        if (phase < 2) {
            d.box = {b.x0 + 0.12f * w, b.y0 + 0.25f * h, b.x1 - 0.12f * w, b.y1};
            d.score = between(0.2f, 0.45f, random);
            return between(0, 1, random) < 0.8f;
        }
        d.box = {b.x0 - 0.06f * w, b.y0 - 0.05f * h, b.x1 + 0.06f * w, b.y1 + 0.03f * h};
        d.score = between(0.3f, 0.6f, random);
        return true;
    };
    for (const float ahead : {30.0f, 42.0f, 60.0f}) {
        lead.ahead = ahead;
        calm("lamps, then the whole car", 19, {lead}, lamps, 15, 1);
    }
    // Two cars far ahead become one wide box.
    const Look melting = [](size_t i, float t, Detection& d, std::mt19937& random) {
        d.score = between(0.35f, 0.6f, random);
        if (i > 0 || t < 3) return i == 0;
        const float more = std::min(1.0f, (t - 3) / 1.2f), w = d.box.width(), h = d.box.height();
        d.box.x1 += 0.9f * w * more;
        d.box.y0 -= 0.35f * h * more;
        d.score = between(0.2f, 0.5f, random);
        return between(0, 1, random) < 0.8f;
    };
    lead.ahead = 80;
    beside.ahead = 85;
    calm("two cars become one box", 26, {lead, beside}, melting, 7, 2);
    // First only the car far ahead is found, then only the nearer one.
    const Look jumping = [](size_t i, float t, Detection& d, std::mt19937& random) {
        d.score = between(0.4f, 0.6f, random);
        if (i == 0 || t < 3) return i == 0 && t < 3;
        const Box b = d.box;
        const float found = std::min(1.0f, 0.5f + (t - 3) / 3), w = b.width() * found, h = b.height() * found, up = 8 * (1 - found);
        d.box = {(b.x0 + b.x1 - w) / 2, b.y1 - up - h, (b.x0 + b.x1 + w) / 2, b.y1 - up};
        d.score = between(0.2f, 0.5f, random);
        return between(0, 1, random) < 0.8f;
    };
    scene::Body far = lead, near = lead;
    far.ahead = 110;
    near.ahead = 49;
    calm("the box jumps to a nearer car", 25, {far, near}, jumping, 7, 5);
}

/// Somebody in front of us, and how the detector sees him.
struct Emergency {
    scene::Body body;
    float speed = 100 / 3.6f;                           ///< Own one [m/s]
    float brakes = 6;                                   ///< [m/s²]; 0 = found standing at body.ahead
    float dt = 0.1f, missed = 0;                        ///< Between two pictures [s], share of pictures without him
    bool dark = false;                                  ///< Night: of a vehicle the band with its lamps is seen, no wheels
};

/// Drives behind him, he brakes, we do not. At most `never` of 100 runs may stay silent, and the
/// others must have the alert `early` seconds before contact on average.
void warnsWhenBraking(const char* name, const Emergency& e, AlertKind kind, int never, float early) {
    int silent = 0;
    float sum = 0;
    for (unsigned seed = 1; seed <= 100; ++seed) {
        scene::Run r(e.speed);
        r.camera.noise = 0.8f;
        r.camera.random.seed(seed);
        r.bodies = {e.body};
        scene::Body& b = r.bodies[0];
        if (e.brakes <= 0) b.speed = -e.speed;
        std::mt19937 random(seed);
        Warner warner;
        float heard = -1, t = 0;
        for (; b.ahead > 0.3f; t += e.dt) {
            if (e.brakes > 0 && t > 5) b.speed = std::max(-e.speed, b.speed - e.brakes * e.dt);
            r.step([&](size_t, Detection& d) {
                d.dark = e.dark;
                if (e.dark) d.box.y1 -= 0.1f * d.box.height();
                return between(0, 1, random) < e.missed;
            }, e.dt);
            for (float later = 0; later < e.dt - 0.01f; later += 0.05f)
                if (display(r, warner, later).kind == kind && heard < 0) heard = t + later;
        }
        if (heard < 0) ++silent;
        else sum += t - heard;
    }
    const float mean = silent < 100 ? sum / static_cast<float>(100 - silent) : 0;
    if (silent > never || mean < early) std::printf("%s: silent in %d of 100, else %.2f s before contact\n", name, silent, mean);
    CHECK(silent <= never);
    CHECK(mean >= early);
}

/// What the calm above must not cost: a car that brakes hard, at few pictures or poorly seen, and people.
void realDanger() {
    Emergency e;
    e.body.ahead = 1.2f * e.speed;
    e.body.wander = 0.02f;
    warnsWhenBraking("car brakes", e, AlertKind::CLOSING_IN, 0, 1.4f);
    e.brakes = 9;
    warnsWhenBraking("car brakes hard", e, AlertKind::CLOSING_IN, 0, 1.2f);
    e.dt = 0.33f;
    warnsWhenBraking("car brakes hard, 3 pictures/s", e, AlertKind::CLOSING_IN, 0, 0.9f);
    e = Emergency();
    e.body.ahead = 1.2f * e.speed;
    e.body.score = 0.4f;
    e.missed = 0.3f;
    warnsWhenBraking("car brakes, poorly seen", e, AlertKind::CLOSING_IN, 2, 0.9f);
    e.missed = 0.5f;
    warnsWhenBraking("car brakes, seen in every other picture", e, AlertKind::CLOSING_IN, 15, 0.7f);
    e.body = somebody(1.7f);
    e.body.ahead = 35;
    e.body.score = 0.41f;
    e.speed = kTown;
    e.brakes = 0;
    warnsWhenBraking("person, seen in every other picture", e, AlertKind::PERSON_AHEAD, 15, 1.0f);
}

/// But a car that stands in the dark is still told in time.
void standingInTheDark() {
    Approach a;
    a.body.score = 0.45f;
    a.body.wander = 0.04f;
    for (const float speed : {kTown, kCountry, 119 / 3.6f}) {
        a.speed = speed;
        warns("car in the dark", a, AlertKind::CLOSING_IN, 1.8f);
    }
}

/// The boxes are less sure at night and yet must not hold back the warning that the car ahead brakes: it already waits for a
/// second look at the picture.
void brakingInTheDark() {
    Emergency e;
    e.dark = true;
    e.speed = 80 / 3.6f;
    e.body.ahead = 1.2f * e.speed;
    e.body.score = 0.45f;
    e.body.wander = 0.03f;
    warnsWhenBraking("car brakes in the dark", e, AlertKind::CLOSING_IN, 2, 1.14f);
    e.brakes = 8;
    warnsWhenBraking("car brakes hard in the dark", e, AlertKind::CLOSING_IN, 2, 1.03f);
}

} // namespace

int main() {
    peopleOfEverySize();
    hillyRoads();
    quickApproach();
    nothingInTheWay();
    unsteadyBoxes();
    standingInTheDark();
    brakingInTheDark();
    realDanger();
    return REPORT();
}
