/// Draws with a real OpenGL ES 3.0 driver and looks at the pixels.
#include "../../src/view/math.hpp"
#include "../../tools/view/offscreen.hpp"
#include "../../tools/view/scenes.hpp"
#include "../../tools/view/streets.hpp"
#include "check.hpp"
#include "miles/live_view.hpp"
#include <algorithm>
#include <memory>

using namespace miles;
using namespace miles::view;

namespace {

constexpr float kStep = 0.1f;             ///< The largest one the view accepts
constexpr int   kPictures = 15;           ///< Until everything has come to rest

LiveView::AssetLoader assets() {
    const std::string here = __FILE__;
    return folderAssets(here.substr(0, here.find_last_of("/\\") + 1) + "../../../android/app/src/main/assets");
}

struct Studio {
    Offscreen gl;
    std::unique_ptr<LiveView> view;
    int errors = 0;

    Studio() { if (gl.ok()) renew(); }
    void renew() {
        gl.resize(200, 400);
        view = std::make_unique<LiveView>(assets());
        CHECK(view->init());
    }
    void check() { while (glGetError() != GL_NO_ERROR) ++errors; }

    /// Picture after everything has come to rest.
    Shot shoot(const LiveState* state, const ViewOptions& o = {}, int w = 200, int h = 400, int samples = 0) {
        gl.resize(w, h, samples);
        LiveState s;
        if (state) s = *state;
        for (int i = 1; i <= kPictures; ++i) {
            s.t += static_cast<double>(kStep);
            // New looks at the same street arrive all the time.
            if (s.around) { auto a = std::make_shared<Surroundings>(*s.around); a->t = s.t; s.around = a; }
            const bool last = i == kPictures;
            view->draw(state ? &s : nullptr, o, last ? w : 16, last ? h : 16, kStep);
        }
        check();
        return gl.read();
    }
    Shot shoot(const char* scene, const ViewOptions& o = {}, int w = 200, int h = 400) {
        const LiveState s = sceneNamed(scene).at(10);
        return shoot(&s, o, w, h);
    }
};

/// A street in which nothing moves: the surroundings of one moment for a standing car.
LiveState standingStreet(const char* name) {
    LiveState s = streetNamed(name).at(10);
    s.ego.speed = 0;
    s.ego.yaw_rate = 0;
    for (Track& o : s.tracks) { o.vx = 0; o.vy = 0; }
    return s;
}
/// The same moment without them.
LiveState bare(LiveState s) { s.around = nullptr; return s; }
LiveState with(const LiveState& s, std::initializer_list<Thing> things) {
    LiveState o = s;
    auto a = std::make_shared<Surroundings>();
    a->t = s.t;
    a->things = things;
    o.around = a;
    return o;
}

/// Nothing in it moves, so two pictures of it are the same whatever was shown before.
LiveState stillLife() {
    return SceneMaker(0).lanes(3.5f, 0, 50, true, true).add(ObjClass::CAR, 9, 0).lead().add(ObjClass::BUS, 14, -3.5f).add(ObjClass::PERSON, 8, 3).at(10);
}

double brightness(const Shot& s) {
    double sum = 0;
    for (const uint8_t v : s.rgb) sum += v;
    return sum / static_cast<double>(s.rgb.size());
}
int distance(const uint8_t* a, const uint8_t* b) { return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]); }

/// Pixels that differ by more than `limit`, and the box around them.
struct Change { int count = 0, x0 = 1 << 20, y0 = 1 << 20, x1 = -1, y1 = -1; double sum = 0; };
Change change(const Shot& a, const Shot& b, int limit = 24) {
    Change c;
    for (int y = 0; y < a.height; ++y) for (int x = 0; x < a.width; ++x) {
        const int d = distance(a.at(x, y), b.at(x, y));
        c.sum += d;
        if (d <= limit) continue;
        ++c.count;
        c.x0 = std::min(c.x0, x); c.x1 = std::max(c.x1, x);
        c.y0 = std::min(c.y0, y); c.y1 = std::max(c.y1, y);
    }
    return c;
}

/// The grid on the ground is faint; its place depends on the way driven before.
#define SAME(a, b) CHECK(change(a, b, 40).count == 0)

/// Where the own car is: the pixels that change with its paint.
Change ownCar(Studio& s, ViewOptions o, int w, int h) {
    o.paint = 2;
    const Shot dark = s.shoot("empty", o, w, h);
    o.paint = 0;
    return change(dark, s.shoot("empty", o, w, h), 40);
}

void everySceneWithoutErrors(Studio& s) {
    int n = 0;
    for (const std::string& name : sceneNames()) {
        ViewOptions o;
        o.angle  = static_cast<ViewAngle>(n % 3);
        o.night  = n % 2 == 0;
        o.detail = n % 5 % 3;
        o.paint  = n;
        const Shot shot = s.shoot(name.c_str(), o);
        CHECK(brightness(shot) > 5 && brightness(shot) < 250);
        ++n;
    }
    CHECK(s.errors == 0);
}

void carAndPaints(Studio& s) {
    CHECK(LiveView::paintCount() >= 8);
    s.renew();
    std::vector<Shot> shots;
    for (int p = 0; p < LiveView::paintCount(); ++p) {
        ViewOptions o;
        o.paint = p;
        shots.push_back(s.shoot("empty", o));
    }
    for (size_t a = 0; a < shots.size(); ++a) for (size_t b = 0; b < a; ++b) CHECK(change(shots[a], shots[b], 20).count > 300);
    // Wrong numbers fall back to the first paint.
    for (const int p : {-1, 1000}) {
        ViewOptions o;
        o.paint = p;
        SAME(s.shoot("empty", o), shots[0]);
    }
}

void looks(Studio& s) {
    ViewOptions day;
    day.night = false;
    for (const char* scene : {"empty", "motorway"}) {
        const double dark = brightness(s.shoot(scene)), light = brightness(s.shoot(scene, day));
        CHECK(dark < 60);
        CHECK(light > 150);
    }
}

/// Own car inside the free part of the picture, centred, and of a sensible size.
void placeOfTheCar(Studio& s) {
    struct Case { int w, h; float left, top, right, bottom; };
    const Case cases[] = {{216, 468, 0, 0, 0, 0},      {216, 468, 0, 0.3f, 0, 0.15f},   {468, 216, 0, 0, 0, 0}, {468, 216, 0.38f, 0, 0, 0},
                          {468, 216, 0, 0, 0.4f, 0},   {360, 200, 0, 0, 0, 0},          {200, 360, 0, 0, 0, 0}, {320, 240, 0, 0.1f, 0, 0},
                          {240, 320, 0, 0, 0, 0.25f},  {300, 300, 0.2f, 0.1f, 0, 0.1f}, {500, 180, 0, 0, 0, 0}};
    for (const Case& c : cases) for (const ViewAngle angle : {ViewAngle::CHASE, ViewAngle::TOP}) {
        ViewOptions o;
        o.angle = angle;
        o.cover_left = c.left; o.cover_top = c.top; o.cover_right = c.right; o.cover_bottom = c.bottom;
        const Change car = ownCar(s, o, c.w, c.h);
        const double w = c.w, h = c.h, free_w = w * static_cast<double>(1 - c.left - c.right), free_h = h * static_cast<double>(1 - c.top - c.bottom);
        CHECK(car.x0 >= w * static_cast<double>(c.left) - 1 && car.x1 <= w * static_cast<double>(1 - c.right));
        CHECK(car.y0 >= h * static_cast<double>(c.top) - 1 && car.y1 <= h * static_cast<double>(1 - c.bottom));
        NEAR(0.5 * (car.x0 + car.x1 + 1), w * static_cast<double>(c.left) + 0.5 * free_w, 0.03 * w + 1);
        const double wide = (car.x1 - car.x0) / std::min(free_w, free_h);
        CHECK(wide > 0.12 && wide < 0.55);
        CHECK(car.y1 - h * static_cast<double>(c.top) > 0.5 * free_h);      // road ahead gets the larger part
    }
}

/// Colour of the space between us and the car ahead.
void alertColours(Studio& s) {
    const auto tone = [&](AlertLevel level) {
        const LiveState state = SceneMaker(24).lanes(3.7f).add(ObjClass::CAR, 20, 0).lead().alert(AlertKind::CLOSING_IN, level).at(10);
        const Shot shot = s.shoot(&state);
        double sum[3] = {};
        // The path lies in the middle column above the roof of the own car.
        const Change car = ownCar(s, {}, 200, 400);
        CHECK(car.count > 0 && car.y0 > 40);
        if (!car.count || car.y0 <= 40) return V3{};
        for (int y = car.y0 - 40; y < car.y0 - 12; ++y) for (int x = 92; x < 108; ++x) for (int c = 0; c < 3; ++c) sum[c] += shot.at(x, y)[c];
        return V3{static_cast<float>(sum[0]), static_cast<float>(sum[1]), static_cast<float>(sum[2])};
    };
    const V3 calm = tone(AlertLevel::NONE), caution = tone(AlertLevel::CAUTION), critical = tone(AlertLevel::CRITICAL);
    CHECK(calm.z > 1.25f * calm.x);                                         // blue
    CHECK(caution.x > 1.5f * caution.z && caution.y > 1.15f * caution.z);   // amber
    CHECK(critical.x > 1.6f * critical.z && critical.x > 1.6f * critical.y);   // red
}

void onlyWhatIsMeasured(Studio& s) {
    s.renew();
    // Without any measurement: the own car on empty ground, the same as with an empty state.
    const Shot nothing = s.shoot(static_cast<const LiveState*>(nullptr)), empty = s.shoot("empty");
    SAME(nothing, empty);
    // Left of the car there is nothing but ground: no lines, no scenery.
    int edges = 0;
    for (int y = 220; y < 395; ++y) for (int x = 2; x < 50; ++x) edges += distance(empty.at(x, y), empty.at(x + 1, y)) > 45;
    CHECK(edges == 0);

    // One road user more changes the picture where it is, and nowhere else.
    const LiveState free = SceneMaker(0).at(10), one = SceneMaker(0).add(ObjClass::CAR, 14, -3.4f).at(10);
    const Shot a = s.shoot(&free), b = s.shoot(&one);
    const Change c = change(a, b);
    CHECK(c.count > 150);
    CHECK(c.x1 < 110);

    // Uncertain ones are clearly weaker.
    const LiveState vague = SceneMaker(0).add(ObjClass::CAR, 14, -3.4f, 0, 0, false).at(10);
    const Change weak = change(a, s.shoot(&vague));
    CHECK(weak.sum < 0.6 * c.sum && weak.sum > 0.1 * c.sum);

    // Far beyond the range of the camera, behind us, or without a number: not drawn.
    LiveState wrong = SceneMaker(0).add(ObjClass::CAR, 400, 0).add(ObjClass::CAR, -200, 3).add(ObjClass::CAR, 14, 3).at(10);
    wrong.tracks[2].id = 0;
    SAME(a, s.shoot(&wrong));
}

/// The driver must never see a front or a rear that nobody has measured: both ends give the same picture.
void withoutFrontAndRear(Studio& s) {
    s.renew();
    const LiveState empty = SceneMaker(0).at(10);
    const Shot none = s.shoot(&empty);
    const auto lamps = [](const Shot& p) {
        int n = 0;
        for (int y = 0; y < 220; ++y) for (int x = 0; x < p.width; ++x) { const uint8_t* c = p.at(x, y); n += c[0] > 90 && c[0] > 2 * c[1] && c[0] > 2 * c[2]; }
        return n;
    };
    for (const ObjClass cls : {ObjClass::CAR, ObjClass::TRUCK, ObjClass::BUS, ObjClass::MOTORCYCLE, ObjClass::BICYCLE}) {
        LiveState away = SceneMaker(0).add(cls, 12, -3).at(10);
        away.tracks[0].heading = 0.3f;
        LiveState coming = away;
        coming.tracks[0].heading = 0.3f - kPi;
        const Shot rear = s.shoot(&away), front = s.shoot(&coming);
        CHECK(change(rear, front).count > 60);                 // known: two pictures
        if (cls == ObjClass::CAR) CHECK(lamps(rear) > 5);
        for (LiveState* o : {&away, &coming}) o->tracks[0].heading_sigma = 1.5708f;
        const Shot a = s.shoot(&away), b = s.shoot(&coming);
        CHECK(change(a, b).count == 0);
        CHECK(change(none, a).count > 60);                     // but it is there
        CHECK(lamps(a) == 0);
    }
}

void groundMoves(Studio& s) {
    const auto two = [&](float speed) {
        const LiveState state = SceneMaker(speed).at(10);
        ViewOptions o;
        o.angle = ViewAngle::TOP;
        const Shot a = s.shoot(&state, o);
        LiveState later = state;
        later.t = 10 + (kPictures + 1) * static_cast<double>(kStep);
        s.view->draw(&later, o, 200, 400, 0.1f);
        return change(a, s.gl.read(), 3).count;
    };
    CHECK(two(0) == 0);
    CHECK(two(15) > 200);

    // The dashes of the left line, every 15 m: they come towards us by exactly the way driven.
    s.renew();
    s.gl.resize(200, 400);
    LiveState state = SceneMaker(10).lanes(3.5f, 0, 60, false, false).at(0);
    ViewOptions o;
    o.angle = ViewAngle::TOP;
    const auto after = [&](int metres) {                                    // brightness of the line in each row
        for (int i = 0; i < metres; ++i) {
            state.t += static_cast<double>(kStep);
            s.view->draw(&state, o, 200, 400, kStep);
        }
        const Shot shot = s.gl.read();
        std::vector<int> rows(400);
        for (int y = 0; y < 400; ++y) for (int x = 40; x < 88; ++x) rows[static_cast<size_t>(y)] = std::max(rows[static_cast<size_t>(y)], static_cast<int>(shot.at(x, y)[1]));
        return rows;
    };
    const auto differ = [](const std::vector<int>& a, const std::vector<int>& b, int down) {
        int n = 0;
        for (int y = 40; y < 360; ++y) n += std::abs(a[static_cast<size_t>(y)] - b[static_cast<size_t>(y + down)]) > 60;
        return n;
    };
    const std::vector<int> first = after(90), next = after(1), round = after(14);
    CHECK(differ(first, next, 0) > 10);
    CHECK(differ(first, round, 0) <= 2);
    int best = 0;
    for (int down = -20; down <= 20; ++down) if (differ(first, next, down) < differ(first, next, best)) best = down;
    CHECK(best > 2);                                                        // down the picture = towards us
}

/// Objects of somebody else in a new context. They get the names the view had before.
struct Strangers {
    static constexpr int    kCount = 60;
    static constexpr GLuint kSlot  = 15;                                    // never used by the view
    GLuint buffers[kCount], textures[kCount], arrays[kCount], frames[kCount], renders[kCount];
    Strangers() {
        glGenBuffers(kCount, buffers); glGenTextures(kCount, textures); glGenVertexArrays(kCount, arrays);
        glGenFramebuffers(kCount, frames); glGenRenderbuffers(kCount, renders);
        for (int i = 0; i < kCount; ++i) {
            glBindBuffer(GL_ARRAY_BUFFER, buffers[i]); glBindTexture(GL_TEXTURE_2D, textures[i]); glBindVertexArray(arrays[i]);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, frames[i]); glBindRenderbuffer(GL_RENDERBUFFER, renders[i]);
            glBufferData(GL_ARRAY_BUFFER, 7 + i, nullptr, GL_STATIC_DRAW);
            glEnableVertexAttribArray(kSlot);
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0); glBindVertexArray(0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); glBindRenderbuffer(GL_RENDERBUFFER, 0);
    }
    int alive() const {
        int n = 0;
        for (int i = 0; i < kCount; ++i) {
            // A deleted name can already belong to a new object, so what is in it counts.
            GLint size = 0, enabled = 0;
            glBindBuffer(GL_ARRAY_BUFFER, buffers[i]);
            glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &size);
            glBindVertexArray(arrays[i]);
            glGetVertexAttribiv(kSlot, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled);
            n += (size == 7 + i) + glIsTexture(textures[i]) + (enabled == 1) + glIsFramebuffer(frames[i]) + glIsRenderbuffer(renders[i]);
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0); glBindVertexArray(0);
        return n;
    }
};

// ─── Surroundings ──────────────────────────────────────────────────────
void everyStreetWithoutErrors(Studio& s) {
    int n = 0;
    for (const std::string& name : streetNames()) for (int k = 0; k < 2; ++k, ++n) {
        ViewOptions o;
        o.angle  = static_cast<ViewAngle>(n % 3);
        o.night  = k == 0;
        o.detail = n % 5 % 3;
        const LiveState state = streetNamed(name).at(10);
        const Shot shot = s.shoot(&state, o);
        CHECK(brightness(shot) > 5 && brightness(shot) < 250);
        const LiveState without = bare(state);
        if (state.around->ground) CHECK(change(shot, s.shoot(&without, o), 20).count > 3000);
    }
    CHECK(s.errors == 0);
}

void emptySurroundingsShowNothing(Studio& s) {
    s.renew();
    const LiveState none = stillLife(), empty = with(none, {});
    SAME(s.shoot(&none), s.shoot(&empty));
    LiveState unseen = none;
    auto a = std::make_shared<Surroundings>();
    auto g = std::make_shared<GroundMap>();
    g->rows = 100; g->columns = 80;
    g->x = -8; g->y = -16;
    g->surface.assign(8000, static_cast<uint8_t>(Surface::OTHER));
    g->sure.assign(8000, 0);
    a->ground = g;
    a->t = unseen.t;
    unseen.around = a;
    SAME(s.shoot(&none), s.shoot(&unseen));
}

void trafficLights(Studio& s) {
    const LiveState road = SceneMaker(0).lanes(3.5f).at(10);
    const auto light = [](LightColour c, bool ours, float heading = 3.1415927f) {
        Thing t;
        t.id = 3;
        t.kind = ThingKind::TRAFFIC_LIGHT;
        t.x = 25; t.y = 3.2f; t.bottom = 2.4f; t.height = 3.3f;
        t.heading = heading;
        t.confidence = 0.95f;
        t.colour = c;
        t.ours = ours;
        return t;
    };
    for (const bool night : {true, false}) for (const ViewAngle angle : {ViewAngle::CHASE, ViewAngle::TOP, ViewAngle::DRIVER}) {
        ViewOptions o;
        o.night = night;
        o.angle = angle;
        const int w = 300, h = 600;
        const auto shoot = [&](const Thing& t) { const LiveState state = with(road, {t}); return s.shoot(&state, o, w, h); };
        const Shot dark = shoot(light(LightColour::UNKNOWN, true));
        /// Colour and height of what a lamp adds to the dark light.
        struct Lamp { double r = 0, g = 0, b = 0, y = 0; int n = 0; };
        const auto lamp = [&](LightColour c) {
            const Shot lit = shoot(light(c, true));
            Lamp l;
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
                const uint8_t *p = lit.at(x, y), *q = dark.at(x, y);
                if (distance(p, q) < 150) continue;
                l.r += p[0]; l.g += p[1]; l.b += p[2]; l.y += y; ++l.n;
            }
            l.y /= std::max(l.n, 1);
            return l;
        };
        const Lamp red = lamp(LightColour::RED), yellow = lamp(LightColour::YELLOW), green = lamp(LightColour::GREEN);
        CHECK(red.n >= 12 && yellow.n >= 12 && green.n >= 12);                              // readable: not just a dot
        CHECK(red.r > 2 * red.g && red.r > 2 * red.b);
        CHECK(yellow.r > 1.15 * yellow.g && yellow.g > 1.5 * yellow.b);
        CHECK(green.g > 1.4 * green.r && green.g > 1.2 * green.b);
        CHECK(red.y + 2 < yellow.y && yellow.y + 2 < green.y);
        // Ours is larger than one for other lanes.
        const Shot none = s.shoot(&road, o, w, h);
        CHECK(change(none, dark, 60).count > 1.4 * change(none, shoot(light(LightColour::UNKNOWN, false)), 60).count);
        // From behind there is no colour to see.
        const Shot back = shoot(light(LightColour::RED, false, 0));
        int coloured = 0;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) coloured += distance(back.at(x, y), none.at(x, y)) > 60 && back.at(x, y)[0] > back.at(x, y)[1] + 60;
        if (angle != ViewAngle::TOP) CHECK(coloured == 0);
    }
}

/// Too many signs of the map are none: a post stands there, without a plate.
void signsAreOnlyPosts(Studio& s) {
    const LiveState road = SceneMaker(0).lanes(3.5f).at(10);
    const auto shoot = [&](ThingKind kind, float width, ViewAngle angle) {
        Thing t;
        t.id = 3;
        t.kind = kind;
        t.x = 14; t.y = 3.2f; t.height = 3; t.width = width; t.depth = 0.1f;
        t.confidence = 0.95f;
        if (kind == ThingKind::SIGN) t.bottom = 2;
        const LiveState state = with(road, {t});
        ViewOptions o;
        o.angle = angle;
        return s.shoot(&state, o, 300, 600);
    };
    for (const ViewAngle angle : {ViewAngle::CHASE, ViewAngle::DRIVER}) {
        const Shot sign = shoot(ThingKind::SIGN, 1.8f, angle), post = shoot(ThingKind::POLE, 0.1f, angle);
        SAME(sign, post);
        ViewOptions o;
        o.angle = angle;
        const Shot bare = s.shoot(&road, o, 300, 600);
        CHECK(sign.rgb != bare.rgb);
    }
}

void nothingHidesRoadUsers(Studio& s) {
    // Large things between the eye and a car, a person and the road: what matters is drawn over them or through them.
    const auto thing = [](ThingKind kind, float x, float y, float width, float height, float heading = 0) {
        Thing t;
        t.id = static_cast<uint32_t>(kind) + 1;
        t.kind = kind;
        t.x = x; t.y = y; t.width = width; t.depth = kind == ThingKind::BUILDING ? 8.0f : width; t.height = height; t.heading = heading;
        t.confidence = 1;
        return t;
    };
    for (const bool night : {true, false}) for (const ViewAngle angle : {ViewAngle::CHASE, ViewAngle::TOP, ViewAngle::DRIVER}) {
        ViewOptions o;
        o.night = night;
        o.angle = angle;
        const LiveState free = SceneMaker(0).lanes(3.5f).at(10);
        const LiveState used = SceneMaker(0).lanes(3.5f).add(ObjClass::CAR, 18, 4.5f).add(ObjClass::PERSON, 12, 5.0f).at(10);
        const auto house = {thing(ThingKind::BUILDING, 9, 3.6f, 10, 9), thing(ThingKind::TREE, 10, 4, 5, 8)};
        const LiveState free_behind = with(free, house), used_behind = with(used, house);
        const Change alone = change(s.shoot(&free, o), s.shoot(&used, o)), behind = change(s.shoot(&free_behind, o), s.shoot(&used_behind, o));
        CHECK(alone.count > 150);
        CHECK(behind.count > 0.8 * alone.count && behind.sum > 0.7 * alone.sum);

        // A mast that the map found beside a light is not drawn a second time.
        if (angle == ViewAngle::CHASE) {
            Thing light = thing(ThingKind::TRAFFIC_LIGHT, 16, 3.5f, 0.3f, 3.3f, 3.1415927f), pole = thing(ThingKind::POLE, 16.3f, 4.0f, 0.2f, 3.4f);
            light.bottom = 2.4f;
            const LiveState once = with(free, {light}), twice = with(free, {light, pole}), alone = with(free, {pole});
            SAME(s.shoot(&once, o), s.shoot(&twice, o));
            CHECK(change(s.shoot(&free, o), s.shoot(&alone, o), 40).count > 15);
            // A crown right beside the eye does not cover the street, the same one further ahead is a tree like others.
            const LiveState wood = with(free, {thing(ThingKind::TREE, 0, -4.8f, 14, 14)}), ahead = with(free, {thing(ThingKind::TREE, 14, -7, 8, 14)});
            CHECK(change(s.shoot(&free, o), s.shoot(&wood, o), 20).count < 0.02 * 200 * 400);
            CHECK(change(s.shoot(&free, o), s.shoot(&ahead, o), 20).count > 0.02 * 200 * 400);
            // A house whose foot was hidden has a guessed place: pale, and no line at its edges.
            Thing guess = thing(ThingKind::BUILDING, 16, 5, 12, 9), known = guess;
            guess.confidence = 0.45f;
            const auto sharpest = [&](const Thing& house) {
                const LiveState state = with(free, {house});
                const Shot shot = s.shoot(&state, o), without = s.shoot(&free, o);
                int most = 0;
                for (int y = 0; y < shot.height; ++y) for (int x = 1; x < shot.width; ++x) {
                    if (distance(shot.at(x, y), without.at(x, y)) == 0 || distance(shot.at(x - 1, y), without.at(x - 1, y)) == 0) continue;      // inside
                    int step = 0;
                    for (int k = 0; k < 3; ++k) step += std::abs((shot.at(x, y)[k] - without.at(x, y)[k]) - (shot.at(x - 1, y)[k] - without.at(x - 1, y)[k]));
                    most = std::max(most, step);
                }
                return most;
            };
            if (night) CHECK(sharpest(guess) < 0.5 * sharpest(known));             // by day the lines are hardly brighter than the walls
        }

        // A house on the place where we stand is a wrong measurement and is not drawn; one beside it is.
        const LiveState inside = with(free, {thing(ThingKind::BUILDING, 0, -4, 12, 9)}), next = with(free, {thing(ThingKind::BUILDING, 6, 4, 12, 9)});
        SAME(s.shoot(&free, o), s.shoot(&inside, o));
        CHECK(change(s.shoot(&free, o), s.shoot(&next, o), 20).count > 150);
        // The same for the way of the next second. Only the sky is compared, the ground moves on.
        if (angle == ViewAngle::CHASE) {
            const LiveState moving = SceneMaker(14).at(10);
            const Shot clear = s.shoot(&moving, o);
            const auto sky = [&](float x, float y) {
                const LiveState with_house = with(moving, {thing(ThingKind::BUILDING, x, y, 12, 9)});
                const Shot shot = s.shoot(&with_house, o);
                int n = 0;
                for (int row = 0; row < shot.height / 3; ++row) for (int k = 0; k < shot.width; ++k) n += distance(shot.at(k, row), clear.at(k, row)) > 20;
                return n;
            };
            CHECK(sky(16, -4) == 0);
            CHECK(sky(16, 4) > 100);
        }

        // A traffic light that we have passed is gone, in every look.
        Thing light = thing(ThingKind::TRAFFIC_LIGHT, -4, 1.5f, 0.3f, 5.6f, 3.1415927f);
        light.bottom = 4.7f;
        const LiveState passed = with(free, {light});
        SAME(s.shoot(&free, o), s.shoot(&passed, o));

        // While we stand a house may be right before us; it leaves the lane and the alert visible.
        const auto across = {thing(ThingKind::BUILDING, 6, 0, 24, 9, -1.5707963f)};
        LiveState lead = SceneMaker(0).lanes(3.5f).add(ObjClass::CAR, 22, 0).lead().alert(AlertKind::CLOSING_IN, AlertLevel::CRITICAL).at(10), calm = lead;
        calm.alert = {};
        const LiveState lead_blocked = with(lead, across), calm_blocked = with(calm, across);
        const Shot open_calm = s.shoot(&calm, o), open_lead = s.shoot(&lead, o), hidden_calm = s.shoot(&calm_blocked, o), hidden_lead = s.shoot(&lead_blocked, o);
        double off_calm = 0, off_lead = 0;
        int n = 0;
        for (int y = 0; y < open_calm.height; ++y) for (int x = 0; x < open_calm.width; ++x) {
            if (distance(open_calm.at(x, y), open_lead.at(x, y)) < 90) continue;            // only the path
            off_calm += distance(open_calm.at(x, y), hidden_calm.at(x, y));
            off_lead += distance(open_lead.at(x, y), hidden_lead.at(x, y));
            ++n;
        }
        CHECK(n > 150);
        CHECK(off_calm < 12.0 * n && off_lead < 12.0 * n);
    }
}

/// How far the colour of the path and its marks is from what lies beside them. `calm` and `alert` show an empty road and say where they are.
double apart(const Shot& calm, const Shot& alert, const Shot& shown) {
    double path[3] = {}, beside[3] = {};
    int n = 0, m = 0;
    for (int y = 0; y < alert.height; ++y) {
        int x0 = alert.width, x1 = -1;
        for (int x = 0; x < alert.width; ++x) if (distance(calm.at(x, y), alert.at(x, y)) > 90) { x0 = std::min(x0, x); x1 = std::max(x1, x); }
        if (x1 < x0) continue;
        for (int x = x0; x <= x1; ++x, ++n) for (int c = 0; c < 3; ++c) path[c] += shown.at(x, y)[c];
        for (int k = 4; k < 30; ++k) for (const int x : {x0 - k, x1 + k}) if (x >= 0 && x < alert.width) { ++m; for (int c = 0; c < 3; ++c) beside[c] += shown.at(x, y)[c]; }
    }
    CHECK(n > 150 && m > 150);
    double sum = 0;
    for (int c = 0; c < 3; ++c) sum += std::fabs(path[c] / std::max(n, 1) - beside[c] / std::max(m, 1));
    return sum;
}

void alertsStandOut(Studio& s) {
    struct Case { const char* street; ViewAngle angle; AlertLevel level; };
    const Case cases[] = {{"junction-alert", ViewAngle::CHASE, AlertLevel::CRITICAL}, {"junction-alert", ViewAngle::TOP, AlertLevel::CRITICAL},
                          {"junction-alert", ViewAngle::DRIVER, AlertLevel::CRITICAL}, {"junction-alert", ViewAngle::CHASE, AlertLevel::CAUTION},
                          {"side-roads", ViewAngle::CHASE, AlertLevel::CAUTION}, {"country", ViewAngle::DRIVER, AlertLevel::CAUTION}};
    for (const Case& c : cases) for (const bool night : {true, false}) {
        ViewOptions o;
        o.night = night;
        o.angle = c.angle;
        LiveState calm = standingStreet(c.street);
        Track ahead;
        ahead.id = 99;
        ahead.x = 16;
        ahead.reliable = true; ahead.score = 0.9f; ahead.age = 5;
        calm.tracks.assign(1, ahead);
        calm.lead_id = 99;
        calm.alert = {};
        LiveState alert = calm;
        alert.alert.kind = AlertKind::CLOSING_IN;
        alert.alert.level = c.level;
        alert.alert.track = 99;
        const LiveState bare_calm = bare(calm), bare_alert = bare(alert);
        const Shot street_calm = s.shoot(&calm, o), street = s.shoot(&alert, o), empty_calm = s.shoot(&bare_calm, o), empty = s.shoot(&bare_alert, o);
        CHECK(apart(empty_calm, empty, street) > 0.8 * apart(empty_calm, empty, empty));    // as clear as on an empty road
        // The surroundings step back: less of them than without the alert.
        CHECK(change(empty, street).sum < 0.8 * change(empty_calm, street_calm).sum);
    }
}

/// Outside of traffic lights nothing in a street looks like an alert.
void noAlertColours(Studio& s) {
    for (const char* name : {"side-roads", "village", "autobahn", "country", "t-junction"}) for (const bool night : {true, false}) {
        LiveState state = standingStreet(name);
        state.tracks.clear();                                                               // rear lamps are red, too
        state.lead_id = 0;
        const LiveState without = bare(state);
        ViewOptions o;
        o.night = night;
        o.angle = ViewAngle::DRIVER;                                                        // so are ours
        const Shot a = s.shoot(&without, o), b = s.shoot(&state, o);
        int warm = 0;
        for (int y = 0; y < b.height; ++y) for (int x = 0; x < b.width; ++x) {
            const uint8_t* p = b.at(x, y);
            warm += distance(p, a.at(x, y)) > 20 && p[0] > p[2] + 40;
        }
        CHECK(warm < 12);
    }
}

void nothingPops(Studio& s) {
    s.renew();
    // Surroundings appear, are missing in every third look and vanish: from one picture to the next no place changes by more than a little.
    const LiveState street = standingStreet("side-roads"), none = bare(street);
    s.shoot(&none);
    Shot last = s.gl.read();
    int worst = 0, changed = 0;
    LiveState now = street;
    for (int i = 0; i < 150; ++i) {
        now.t = 20 + i / 60.0;
        const int look = i / 12;
        auto a = std::make_shared<Surroundings>();
        if (i < 100 && look % 3 != 2) *a = *street.around;
        a->t = now.t;
        now.around = a;
        now.tracks = street.tracks;
        s.view->draw(&now, {}, 200, 400, 1.0f / 60);
        const Shot shot = s.gl.read();
        if (i > 1) {
            changed = std::max(changed, change(last, shot, 1).count);
            for (int y = 0; y < shot.height; ++y) for (int x = 0; x < shot.width; ++x) worst = std::max(worst, distance(last.at(x, y), shot.at(x, y)));
        }
        last = shot;
    }
    CHECK(changed > 2000);
    CHECK(worst < 75);                                                      // of 765; the ground changes in 20 steps per second
}

void lossOfTheContext(Studio& s) {
    s.renew();
    const LiveState state = standingStreet("side-roads");
    const Shot before = s.shoot(&state);
    for (int i = 0; i < 3; ++i) {
        s.gl.loseContext();
        s.view->contextLost();
        s.gl.resize(200, 400);
        s.view->draw(nullptr, {}, 200, 400, kStep);                         // before init(): only the background
        CHECK(glGetError() == GL_NO_ERROR);
        CHECK(s.view->init());
        CHECK(s.view->init());                                              // a second time does no harm
    }
    SAME(before, s.shoot(&state));

    s.gl.loseContext();
    s.view->contextLost();
    s.gl.resize(200, 400);
    const Strangers others;
    CHECK(others.alive() == 5 * Strangers::kCount);
    CHECK(s.view->init());
    SAME(before, s.shoot(&state));
    CHECK(others.alive() == 5 * Strangers::kCount);                         // old names are never deleted in the new context
    CHECK(s.errors == 0);
}

int objects() {
    int n = 0;
    for (GLuint i = 1; i < 400; ++i) n += glIsBuffer(i) + glIsTexture(i) + glIsVertexArray(i) + glIsFramebuffer(i) + glIsRenderbuffer(i) + glIsProgram(i) + glIsShader(i);
    return n;
}

void noLeaks(Studio& s) {
    s.gl.resize(64, 64);
    s.view.reset();
    const int without = objects();
    s.renew();
    s.shoot("dense");
    const LiveState street = standingStreet("junction");
    s.shoot(&street);
    s.gl.resize(64, 64);
    s.view->draw(nullptr, {}, 64, 64, kStep);
    const int with = objects();
    CHECK(with > without + 20);
    for (int i = 0; i < 12; ++i) s.shoot("city", {}, 40 + 7 * i, 90 - 3 * i);
    // Maps of another size need another texture; the old one goes.
    for (const int rows : {40, 200, 90}) {
        LiveState other = street;
        auto a = std::make_shared<Surroundings>(*street.around);
        auto g = std::make_shared<GroundMap>(*a->ground);
        g->rows = rows;
        g->surface.resize(static_cast<size_t>(rows * g->columns));
        g->sure.resize(g->surface.size());
        g->version += static_cast<uint32_t>(rows);
        a->ground = g;
        other.around = a;
        s.shoot(&other);
    }
    s.shoot(&street);
    s.gl.resize(64, 64);
    s.view->draw(nullptr, {}, 64, 64, kStep);
    CHECK(objects() == with);                                               // changing the size leaves nothing behind
    s.view.reset();
    CHECK(objects() == without);
    s.renew();
}

void unusualCalls(Studio& s) {
    s.renew();
    s.gl.resize(200, 400);
    glClearColor(1, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    const Shot untouched = s.gl.read();
    for (const auto& size : {std::pair<int, int>{0, 400}, {200, 0}, {0, 0}, {-5, 20}}) s.view->draw(nullptr, {}, size.first, size.second, kStep);
    CHECK(change(untouched, s.gl.read(), 0).count == 0);
    for (const auto& size : {std::pair<int, int>{1, 1}, {1, 400}, {200, 1}, {3, 2}}) s.view->draw(nullptr, {}, size.first, size.second, kStep);

    // Covers that leave no room, unknown angles and broken numbers must not disturb the next picture.
    const LiveState good = stillLife();
    const Shot expected = s.shoot(&good);
    for (int i = 0; i < 40; ++i) {
        const float bad[] = {NAN, INFINITY, -INFINITY, 1e20f, -3};
        const float v = bad[i % 5];
        LiveState st = sceneNamed(sceneNames()[static_cast<size_t>(i) % sceneNames().size()]).at(10 + 0.03 * i);
        st.ego.speed = v; st.ego.accel = v; st.lanes.left.c1 = v; st.lanes.curvature = v;
        for (Track& t : st.tracks) { t.y = v; t.vx = v; t.height = v; }
        ViewOptions o;
        o.cover_left = i % 2 ? v : 0.7f; o.cover_right = i % 3 ? 0.6f : v; o.cover_top = v; o.cover_bottom = i % 4 ? 0.2f : 1;
        o.angle = static_cast<ViewAngle>(i % 7);
        o.detail = i - 20;
        s.view->draw(&st, o, 200, 400, v);
    }
    s.check();
    for (int i = 0; i < 6; ++i) s.shoot(&good);                             // the camera needs a while to come back
    SAME(expected, s.shoot(&good));
    CHECK(s.errors == 0);

    // The target of the caller stays bound, and leftovers of other code do not matter.
    GLint target = 0, now = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &target);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 5, 5);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
    glDepthFunc(GL_GREATER);
    LiveState next = good;
    next.t = 10 + (kPictures + 1) * static_cast<double>(kStep);
    s.view->draw(&next, {}, 200, 400, 0);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &now);
    CHECK(target != 0 && now == target);
    SAME(expected, s.gl.read());
}

void detailAndSamples(Studio& s) {
    // Every level shows the same scene; reflections only make a difference on the road.
    ViewOptions o;
    o.detail = 0;
    const Shot plain = s.shoot("following", o);
    o.detail = 1;
    const Shot normal = s.shoot("following", o);
    CHECK(change(plain, normal, 60).count < 200 * 400 / 12);
    // A window with its own smoothing gets the same picture as one without.
    s.renew();
    const LiveState state = stillLife();
    const Shot own = s.shoot(&state, o);
    SAME(own, s.shoot(&state, o, 200, 400, 4));
}

void missingAssets(Studio& s) {
    std::vector<uint8_t> data;
    assets()("view/models.bin", data);
    int asked = 0, mode = 0;
    LiveView view([&](const std::string& name, std::vector<uint8_t>& out) {
        ++asked;
        CHECK(name == "view/models.bin");
        out = data;
        if (mode == 1) out.resize(out.size() / 2);
        return mode != 0;
    });
    s.gl.resize(100, 100);
    for (mode = 0; mode < 2; ++mode) {
        CHECK(!view.init());
        view.draw(nullptr, {}, 100, 100, kStep);
        CHECK(glGetError() == GL_NO_ERROR);
        const Shot shot = s.gl.read();
        CHECK(brightness(shot) < 60 && change(shot, shot).count == 0);
    }
    CHECK(view.init());
    CHECK(asked == 3);
    LiveView none(nullptr);
    CHECK(!none.init());
}

} // namespace

int main() {
    Studio s;
    if (!s.gl.ok()) { std::printf("No OpenGL ES 3.0 here\n"); return 1; }
    std::printf("%s, %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    everySceneWithoutErrors(s);
    carAndPaints(s);
    looks(s);
    placeOfTheCar(s);
    alertColours(s);
    onlyWhatIsMeasured(s);
    withoutFrontAndRear(s);
    groundMoves(s);
    everyStreetWithoutErrors(s);
    emptySurroundingsShowNothing(s);
    trafficLights(s);
    signsAreOnlyPosts(s);
    nothingHidesRoadUsers(s);
    alertsStandOut(s);
    noAlertColours(s);
    nothingPops(s);
    lossOfTheContext(s);
    noLeaks(s);
    unusualCalls(s);
    detailAndSamples(s);
    missingAssets(s);
    CHECK(s.errors == 0);
    return REPORT();
}
