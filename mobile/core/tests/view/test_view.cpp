/// Draws with a real OpenGL ES 3.0 driver and looks at the pixels.
#include "../../src/view/math.hpp"
#include "../../tools/view/offscreen.hpp"
#include "../../tools/view/scenes.hpp"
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

void lossOfTheContext(Studio& s) {
    s.renew();
    const LiveState state = stillLife();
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
    s.gl.resize(64, 64);
    s.view->draw(nullptr, {}, 64, 64, kStep);
    const int with = objects();
    CHECK(with > without + 20);
    for (int i = 0; i < 12; ++i) s.shoot("city", {}, 40 + 7 * i, 90 - 3 * i);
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
    groundMoves(s);
    lossOfTheContext(s);
    noLeaks(s);
    unusualCalls(s);
    detailAndSamples(s);
    missingAssets(s);
    CHECK(s.errors == 0);
    return REPORT();
}
