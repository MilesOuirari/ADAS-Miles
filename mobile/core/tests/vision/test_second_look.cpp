/// The second look at vehicles that begin to become dangerous: who grows, what stands on the road, and what follows from it.

#include "check.hpp"
#include "../../src/vision/scene_field.hpp"
#include "../../src/vision/second_look.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <string>
#include <utility>

using namespace miles;

namespace {

using Word = SecondLook::Word;
constexpr int kWidth = 640, kHeight = 480;
constexpr int kNetwork = 640;                             // width of the pictures that the scene network gets [px]
constexpr float kLens = 1.7f;                             // from the lens to the bumper [m]

/// The rear of a car as brightness over -1..1 in both directions: window, body, plate, lamps, shadow below.
float rear(float x, float y, bool lamps) {
    if (y > 0.8f) return 15;
    if (std::fabs(x) > 0.62f && std::fabs(x) < 0.9f && y > -0.1f && y < 0.25f) return lamps ? 255 : 90;
    if (y < -0.35f) return std::fabs(x) < 0.8f + 0.4f * (y + 0.35f) ? 35 : 80;
    if (std::fabs(x) < 0.25f && y > 0.2f && y < 0.45f) return 190;
    return 110 - 25 * y;
}

/// A street with one car in it.
struct Street {
    float middle = 330, foot = 300, width = 80;           ///< Of the car [px]
    bool  lamps = false;
    float noise = 4;
    unsigned seed = 1;
    Box box() const { return {middle - width / 2, foot - 0.8f * width, middle + width / 2, foot}; }
    Image at(Time t) const {
        Image m;
        m.t = t;
        m.cam = {kWidth, kHeight, 500, 500, kWidth / 2 - 0.5f, kHeight / 2 - 0.5f};
        m.gray.resize(static_cast<size_t>(kWidth * kHeight));
        m.rgb.assign(m.gray.size() * 3, 80);
        std::mt19937 random(seed + static_cast<unsigned>(std::lround(100 * t)));
        std::normal_distribution<float> grain(0, noise);
        const Box b = box();
        for (int y = 0; y < kHeight; ++y) for (int x = 0; x < kWidth; ++x) {
            const float u = 2 * (static_cast<float>(x) - b.x0) / b.width() - 1, v = 2 * (static_cast<float>(y) - b.y0) / b.height() - 1;
            const bool  car = std::fabs(u) < 1 && std::fabs(v) < 1;
            const float light = car ? rear(u, v, lamps) : y > 230 ? 70 + 0.05f * static_cast<float>(x) : 130;
            m.gray[static_cast<size_t>(y * kWidth + x)] = static_cast<uint8_t>(std::clamp(light + grain(random), 0.0f, 255.0f));
        }
        return m;
    }
};

Track car(const Box& box, float x, float vx, uint32_t id = 7) {
    Track o;
    o.id = id;
    o.box = box;
    o.x = x; o.vx = vx;
    o.in_path = true;
    return o;
}

/// What the scene network answers if it sees `inside` in the box, and `foot` in the lowest part of it.
SceneLook field(const Box& box, Surface inside, Surface foot, float share = 0.3f) {
    const float cell = 4;
    SceneLook l;
    l.columns = 64; l.rows = 40;
    l.area = {0, 0, 64 * cell, 40 * cell};
    for (int r = 0; r < l.rows; ++r) for (int c = 0; c < l.columns; ++c) {
        const float x = (static_cast<float>(c) + 0.5f) * cell, y = (static_cast<float>(r) + 0.5f) * cell;
        const bool  in = x > box.x0 && x < box.x1 && y > box.y0 && y < box.y1;
        l.surface.push_back(static_cast<uint8_t>(!in ? Surface::ROAD : y > box.y1 - share * box.height() ? foot : inside));
    }
    l.score.assign(l.surface.size(), 255);
    return l;
}

/// The present picture against an earlier one, with the growth that the closing speed claims.
Word nears(const Street& before, const Street& now, float claimed) {
    return SecondLook::nears(cutOut(before.at(1), before.box(), 0, 48), cutOut(now.at(1.4), now.box(), 0.6f, 48), claimed);
}

void whoComesNearerGrows() {
    for (const float width : {24.0f, 80.0f, 200.0f}) for (const float grown : {1.12f, 1.25f, 1.6f}) {
        Street before, now;
        before.width = width;
        now.width = width * grown;
        now.middle += 0.1f * width;
        now.foot += 0.12f * width;
        CHECK(nears(before, now, grown) == Word::YES);
        CHECK(nears(before, now, 1 + 0.85f * (grown - 1)) == Word::YES);         // comes even faster than measured
        now.lamps = true;                                 // begins to brake
        CHECK(nears(before, now, grown) == Word::YES);

        // Three times as fast as it really comes: what is claimed is wrong, but the danger is not.
        if (grown > 1.2f && width > 50) CHECK(nears(before, now, std::min(2.2f, 1 + 3 * (grown - 1))) == Word::YES);

        // The box grew, but the car in it did not: it holds something else, too.
        Street same = before;
        same.middle += 0.1f * width;
        CHECK(nears(before, same, grown) == Word::NO);
        same.lamps = true;
        CHECK(nears(before, same, grown) == Word::NO);
        Patch wide = cutOut(same.at(1.4), {same.box().x0 - 0.3f * width, same.box().y0, same.box().x1, same.box().y1 + 0.1f * width}, 0.6f, 48);
        CHECK(SecondLook::nears(cutOut(before.at(1), before.box(), 0, 48), wide, grown) == Word::NO);
    }
    {   // A truck so close that it leaves the picture: what is left of it looks the same, but it does come nearer.
        Street before, now;
        before.width = 300; before.middle = 200; before.foot = 440;
        now.width = 480; now.middle = 190; now.foot = 520;
        const Box seen{0, now.box().y0, now.box().x1, kHeight};
        CHECK(SecondLook::nears(cutOut(before.at(1), before.box(), 0, 48), cutOut(now.at(1.4), seen, 0.6f, 48), 1.6f) != Word::NO);
        now = before;                                     // even if nothing at all has changed, nobody knows what is outside
        CHECK(SecondLook::nears(cutOut(before.at(1), before.box(), 0, 48), cutOut(now.at(1.4), now.box(), 0.6f, 48), 1.9f) == Word::NONE);
    }
    Street a, b;
    CHECK(nears(a, b, 1.05f) == Word::NONE);              // so little growth nobody can see
    a.width = b.width = 200;
    CHECK(nears(a, b, 1.09f) == Word::NONE);              // not even in a large picture
    a = b = Street();
    CHECK(nears(a, b, 0.8f) == Word::NONE && nears(a, b, std::nanf("")) == Word::NONE);
    b.middle = 100;                                       // something else stands there now
    Patch other = cutOut(b.at(1.4), a.box(), 0.6f, 48);
    CHECK(SecondLook::nears(cutOut(a.at(1), a.box(), 0, 48), other, 1.3f) == Word::NONE);
    a.width = b.width = 7;                                // too small
    CHECK(nears(a, b, 1.3f) == Word::NONE);
    Image dark = Street().at(1);                          // nothing to see
    std::fill(dark.gray.begin(), dark.gray.end(), uint8_t{3});
    const Patch nothing = cutOut(dark, Street().box(), 0, 48);
    CHECK(!nothing.empty() && SecondLook::nears(nothing, cutOut(dark, Street().box(), 0.6f, 48), 1.3f) == Word::NONE);
    for (const Box& odd : {Box{600, 400, 700, 500}, Box{-50, -50, 40, 40}, Box{-5000, 0, 9000, 400}, Box{0, 0, std::nanf(""), 9}, Box{700, 500, 800, 600}})
        CHECK(cutOut(dark, odd, 0.6f, 48).light.size() <= 40000);
}

void whatLiesOnTheRoad() {
    const Box box{100, 60, 180, 120};
    CHECK(SecondLook::stands(field(box, Surface::ROAD, Surface::ROAD), box) == Word::NO);
    CHECK(SecondLook::stands(field(box, Surface::MARKING, Surface::ROAD), box) == Word::NO);
    CHECK(SecondLook::stands(field(box, Surface::CROSSING, Surface::CROSSING), box) == Word::NO);
    CHECK(SecondLook::stands(field(box, Surface::MOVING, Surface::MOVING), box) == Word::YES);
    CHECK(SecondLook::stands(field(box, Surface::MOVING, Surface::ROAD), box) == Word::NONE);      // a high one, or paint with a queue behind it
    CHECK(SecondLook::stands(field(box, Surface::ROAD, Surface::MOVING), box) != Word::NO);
    CHECK(SecondLook::stands(field(box, Surface::BARRIER, Surface::ROAD), box) == Word::NONE);       // no idea what that is
    CHECK(SecondLook::stands(field(box, Surface::TREE, Surface::ROAD, 0.55f), box) == Word::NO);   // an arrow far away, trees behind it
    CHECK(SecondLook::stands(field(box, Surface::TREE, Surface::ROAD, 0.35f), box) == Word::NONE);
    CHECK(SecondLook::stands(field(box, Surface::MOVING, Surface::ROAD, 0.6f), box) == Word::NONE);  // a dark car of which only the upper part is seen
    SceneLook wheels = field(box, Surface::ROAD, Surface::ROAD);                                   // a dark car: only the wheels are told from the road
    for (int r = 0; r < wheels.rows; ++r) for (int c = 0; c < wheels.columns; ++c) {
        const float x = (static_cast<float>(c) + 0.5f) * 4, y = (static_cast<float>(r) + 0.5f) * 4;
        if (y > 102 && y < 120 && ((x > 100 && x < 108) || (x > 172 && x < 180))) wheels.surface[static_cast<size_t>(r * wheels.columns + c)] = static_cast<uint8_t>(Surface::MOVING);
    }
    CHECK(SecondLook::stands(wheels, box) == Word::NONE);
    const Box far{100, 60, 116, 92};                      // eight spots where the wheels would be
    CHECK(SecondLook::stands(field(far, Surface::ROAD, Surface::ROAD), far) == Word::NO);
    const Box tiny{100, 60, 112, 70};
    CHECK(SecondLook::stands(field(tiny, Surface::ROAD, Surface::ROAD), tiny) == Word::NONE);
    CHECK(SecondLook::stands(SceneLook(), box) == Word::NONE);
    SceneLook broken = field(box, Surface::ROAD, Surface::ROAD);
    broken.surface.resize(100);
    CHECK(SecondLook::stands(broken, box) == Word::NONE);
    broken = field(box, Surface::ROAD, Surface::ROAD);
    broken.score.clear();
    CHECK(SecondLook::stands(broken, box) == Word::NONE);
    // A chip that has failed and gives nothing but zeros must not silence a warning.
    SceneLook empty = field(box, Surface::MOVING, Surface::MOVING);
    const int rows = empty.rows / 2, columns = empty.columns / 2;
    const std::vector<float> zeros(static_cast<size_t>(rows * columns * 4 * scene::kSurfaces), 0.0f);
    scene::read(zeros.data(), rows, columns, empty);
    CHECK(empty.columns == 64 && SecondLook::stands(empty, box) == Word::NONE);
}

/// Pictures at 10 per second. The tracker claims a gap that closes, the street shows what it wants. Says when it was refuted.
struct Drive {
    SecondLook look;
    Street street;
    Time   t = 100;
    float  gap = 40, closing = 12, grows = 0;             ///< `grows`: how fast the picture shows it closing [m/s]
    float  real = 40;
    int    asked = 0;
    ObjClass kind = ObjClass::CAR;
    bool   refuted = false;
    Closeup last;
    std::function<void(Drive&)> scene = [](Drive&) {};    ///< After every picture
    void run(double seconds) {
        for (int i = 0; i < static_cast<int>(10 * seconds + 0.5); ++i) {
            t += 0.1;
            gap = std::max(5.0f, gap - 0.1f * closing);
            real = std::max(5.0f, real - 0.1f * grows);
            street.width = 500 * 1.8f / (real + kLens) * 2;
            const Image image = street.at(t);
            std::vector<Track> all{car(street.box(), gap, -closing)};
            all[0].cls = kind;
            look.remember(image, all);
            last = look.examine(image, {&all[0]}, kLens, kNetwork);
            asked += last.track != 0;
            scene(*this);
            look.judge(t, all);
            refuted = all[0].refuted;
        }
    }
};

void onlyContradictionCounts() {
    {   // A car that comes nearer, seen by both, and the same without any answer of the scene network.
        for (const bool answers : {true, false}) {
            Drive d;
            d.grows = 12;
            if (answers) d.scene = [](Drive& x) { if (x.last.track) x.look.answer(x.last.track, x.last.t, x.last.box, field(x.last.box, Surface::MOVING, Surface::ROAD)); };
            for (int i = 0; i < 25; ++i) { d.run(0.1); CHECK(!d.refuted); }
            CHECK(d.asked >= 22);                         // at every picture
        }
    }
    {   // The tracker is wrong: known long before a warning would come.
        Drive d;
        d.run(0.3);
        CHECK(!d.refuted);
        d.run(0.4);
        CHECK(d.refuted);
        d.grows = 14;                                     // and the car in front really brakes a moment later: heard within half a second
        d.gap = d.real;
        d.closing = 14;
        d.run(0.5);
        CHECK(!d.refuted);
    }
    {   // Paint on the road grows as it should, but nothing stands there. One answer is not enough, two are.
        Drive d;
        d.grows = 12;
        int heard = 0, first = 0;
        d.scene = [&](Drive& x) {
            if (!x.last.track) return;
            x.look.answer(x.last.track, x.last.t, x.last.box, field(x.last.box, Surface::MARKING, Surface::ROAD));
            ++heard;
        };
        for (int i = 0; i < 10; ++i) { d.run(0.1); if (d.refuted && !first) first = heard; }
        CHECK(first == 2);
        d.scene = [](Drive&) {};                          // the network hangs: old answers do not count for ever
        d.run(1.2);
        CHECK(!d.refuted);
    }
    {   // An arrow with a queue behind it: from far away its box shows the queue above clear road, and that defends nobody.
        SecondLook look;
        const Street street;
        const Box box{100, 60, 180, 120};
        std::vector<Track> all{car(street.box(), 30, -12)};
        look.remember(street.at(1), all);
        double t = 1;
        for (const Surface inside : {Surface::MOVING, Surface::MOVING, Surface::MOVING, Surface::MARKING, Surface::MARKING}) {
            CHECK(!all[0].refuted);
            look.answer(all[0].id, t += 0.1, box, field(box, inside, Surface::ROAD));
            look.judge(t, all);
        }
        CHECK(all[0].refuted);
    }
    {   // What was said from far away does not defend for long.
        for (const bool late : {false, true}) {
            SecondLook look;
            const Street street;
            const Box box{100, 60, 180, 120};
            std::vector<Track> all{car(street.box(), 30, -12)};
            look.remember(street.at(1), all);
            look.answer(all[0].id, 1, box, field(box, Surface::MOVING, Surface::MOVING));
            const double t = late ? 1.5 : 1.2;
            look.answer(all[0].id, t, box, field(box, Surface::ROAD, Surface::ROAD));
            look.answer(all[0].id, t + 0.1, box, field(box, Surface::ROAD, Surface::ROAD));
            look.judge(t + 0.1, all);
            CHECK(all[0].refuted == late);
        }
    }
    {   // "Nothing stands there" counts for a second: a slow phone asks only every half second, and its answers come late.
        SecondLook look;
        const Street street;
        const Box box{100, 60, 180, 120};
        std::vector<Track> all{car(street.box(), 30, -12)};
        look.remember(street.at(1), all);
        for (const double t : {1.0, 1.7}) look.answer(all[0].id, t, box, field(box, Surface::ROAD, Surface::ROAD));
        look.judge(1.8, all);
        CHECK(all[0].refuted);
    }
    {   // "It comes nearer" of the growth counts for a full second too: 0.6 s later two pictures without growth silence nobody.
        for (const bool heard : {true, false}) {
            SecondLook look;
            Street street;
            std::vector<Track> all{car(street.box(), 30, -12)};
            const auto see = [&](Time t, float gap, bool ask) {
                street.width = 1800 / (gap + kLens);
                const Image image = street.at(t);
                all[0].box = street.box();
                all[0].x = gap;
                look.remember(image, all);
                if (ask) look.examine(image, {&all[0]}, kLens, 0);
            };
            see(1.0, 24, false); see(1.2, 21.6f, false); see(1.5, 18, heard);
            look.judge(1.5, all);
            CHECK(!all[0].refuted);
            see(1.6, 18, false); see(1.8, 18, false); see(2.1, 18, true);
            look.judge(2.1, all);
            CHECK(all[0].refuted == !heard);
        }
    }
    {   // One odd look among many does not end a doubt, two looks that see a car do.
        SecondLook look;
        const Street street;
        std::vector<Track> all{car(street.box(), 30, -12)};
        look.remember(street.at(1), all);
        double t = 1;
        const auto says = [&](Surface inside) {
            const Box box{100, 60, 180, 120};
            look.answer(all[0].id, t += 0.2, box, field(box, inside, inside));
            look.judge(t, all);
            return all[0].refuted;
        };
        CHECK(!says(Surface::ROAD));
        CHECK(says(Surface::ROAD));
        CHECK(says(Surface::MOVING));
        CHECK(says(Surface::ROAD));
        CHECK(!says(Surface::MOVING));                    // two of the last three
        CHECK(!says(Surface::ROAD));
        CHECK(!says(Surface::ROAD));                      // the car is still among the last three
        CHECK(says(Surface::ROAD));
        CHECK(says(Surface::MOVING));
        CHECK(!says(Surface::MOVING));
    }
    {   // People and riders are not judged, and nobody is after a new start.
        Drive d;
        d.kind = ObjClass::PERSON;
        d.run(1);
        CHECK(!d.refuted && d.asked == 0);
        d.kind = ObjClass::MOTORCYCLE;
        d.run(1);
        CHECK(!d.refuted && d.asked == 0);
        d.kind = ObjClass::TRUCK;
        d.run(1);
        CHECK(d.refuted && d.asked > 0);
        std::vector<Track> all{car(d.street.box(), 30, -12), car(d.street.box(), 30, -12, 8)};
        d.look.judge(d.t, all);
        CHECK(all[0].refuted && !all[1].refuted);
        d.look.answer(99, d.t, d.last.box, SceneLook());  // nobody knows this one
        d.look.reset();
        all[0].refuted = false;
        d.look.judge(d.t, all);
        CHECK(!all[0].refuted);
    }
}

void closeupsFitTheNetwork() {
    const Street street;
    const Image image = street.at(1);
    for (const int network : {640, 960}) for (const Box& box : {Box{290, 236, 370, 300}, Box{5, 200, 60, 240}, Box{610, 440, 660, 500}, Box{0, 0, 640, 480}, Box{320, 235, 332, 245}}) {
        SecondLook look;
        const Track o = car(box, 30, -10);
        look.remember(image, {o});
        const Closeup c = look.examine(image, {&o}, kLens, network);
        CHECK(c.track == o.id && c.t == 1);
        const int w = c.cut.width(), h = c.cut.height();
        CHECK(2 * w >= network);                          // enlarged more, an arrow far away looks like a car to it
        CHECK(w <= kWidth && h <= kHeight && c.cut.rgb.size() == static_cast<size_t>(w * h * 3));
        NEAR(c.box.width(), box.width(), 1e-3);
        NEAR(static_cast<float>(image.cam.cx - c.cut.cam.cx) + c.box.x0, box.x0, 1e-3);           // the same place in the picture
        NEAR(static_cast<float>(image.cam.cy - c.cut.cam.cy) + c.box.y0, box.y0, 1e-3);
        if (box.x1 < kWidth && box.x0 >= 0 && box.width() < 600) CHECK(c.box.x0 >= 0 && c.box.x1 <= static_cast<float>(w));
        CHECK(!look.examine(image, {&o}, kLens, network).track);     // asked just now
    }
    // The worst comes first, and everybody has a turn.
    SecondLook look;
    const Track a = car({290, 236, 370, 300}, 30, -10, 1), b = car({400, 236, 450, 280}, 40, -10, 2);
    look.remember(image, {a, b});
    CHECK(look.examine(image, {&b, &a}, kLens, kNetwork).track == 2);
    CHECK(look.examine(image, {&b, &a}, kLens, kNetwork).track == 1);
    // Also in the long run, at ten pictures per second: the second one is not forgotten because the worst may be looked at again.
    int turns[3] = {0, 0, 0};
    for (int i = 0; i < 10; ++i) {
        Image next = image;
        next.t = 2 + 0.1 * i;
        ++turns[look.examine(next, {&b, &a}, kLens, kNetwork).track];
    }
    CHECK(turns[0] == 0 && turns[1] == 5 && turns[2] == 5);
    // Who comes while the network rests keeps the turn: 30 pictures per second, every second one finds it free.
    turns[1] = turns[2] = 0;
    for (int i = 0; i < 30; ++i) {
        Image next = image;
        next.t = 3.2 + i / 30.0;
        ++turns[look.examine(next, {&b, &a}, kLens, i % 2 ? 0 : kNetwork).track];
    }
    CHECK(turns[1] >= 7 && turns[2] >= 7);
    // Nobody knows how large the closeup must be before the network is there.
    Image early = image;
    early.t = 4.5;
    CHECK(!look.examine(early, {&a}, kLens, 0).track);
    // Without colours nobody can be asked, and who is hidden now is not looked at.
    Image grey = image;
    grey.t = 5;
    grey.rgb.clear();
    CHECK(!look.examine(grey, {&a}, kLens, kNetwork).track);
    Track hidden = a;
    hidden.unseen = 0.1f;
    Image later = image;
    later.t = 6;
    CHECK(!look.examine(later, {&hidden}, kLens, kNetwork).track);
}

/// Several are dangerous at once. The network is free in every `every`-th picture, needs a third of that time for a look and tells the truth.
struct Crowd {
    SecondLook look;
    std::vector<Track> all;                               ///< The worst first
    std::string real;                                     ///< Letters of those that stand there, a = number 1. The others are paint
    uint32_t stranger = 0;                                ///< Not 0: somebody seems to be worse than all, and gets a new number every fourth picture
    Time     t = 1;
    int      count = 0;                                   ///< Pictures
    Closeup  asked;
    explicit Crowd(uint32_t size) { for (uint32_t i = 1; i <= size; ++i) all.push_back(car({300, 200, 340, 232}, 30, -1, i)); }
    /// Letters of those who were looked at, a capital one if that vehicle is not believed when the answer is there.
    std::string run(int pictures, double step, int every = 1) {
        std::string turns;
        for (const int end = count + pictures; count < end; ++count) {
            const Image image = Street().at(t += step);
            std::vector<Track> seen;
            if (stranger) seen.push_back(car({200, 200, 240, 232}, 30, -1, stranger + static_cast<uint32_t>(count) / 4));
            seen.insert(seen.end(), all.begin(), all.end());
            std::vector<const Track*> worst;
            for (const Track& o : seen) worst.push_back(&o);
            const bool heard = asked.track && count % every == (every + 1) / 3 % every;
            const Closeup c = heard ? std::exchange(asked, Closeup()) : Closeup();
            const Surface shows = real.find(letter(c)) != std::string::npos ? Surface::MOVING : Surface::ROAD;
            if (heard) look.answer(c.track, c.t, c.box, field(c.box, shows, shows));
            look.remember(image, seen);
            Closeup next = look.examine(image, worst, kLens, count % every ? 0 : kNetwork);
            look.judge(t, all);
            if (heard && c.track <= all.size() && all[c.track - 1].refuted && !turns.empty()) turns.back() = static_cast<char>(turns.back() - 'a' + 'A');
            if (next.track) { asked = std::move(next); turns += letter(asked); }
        }
        return turns;
    }
    char letter(const Closeup& c) const { return c.track > all.size() ? '?' : static_cast<char>('a' + c.track - 1); }
};

void everybodyHasATurn() {
    {   // One contradiction alone helps nobody: the worst is judged as early as if it were alone, then the next one.
        Crowd alone(1), two(2), three(3);
        CHECK(alone.run(5, 0.2) == "aAAAa");
        CHECK(two.run(5, 0.2) == "aAbBa");
        CHECK(three.run(7, 0.1) == "aAbBcCa");
        bool lapsed = false;
        for (int i = 0; i < 20; ++i) { two.run(1, 0.2); lapsed |= !two.all[0].refuted || !two.all[1].refuted; }
        CHECK(!lapsed);
    }
    {   // Whoever stands there needs no second look at once.
        Crowd c(2);
        c.real = "a";
        CHECK(c.run(4, 0.2) == "abBa");
        CHECK(!c.all[0].refuted && c.all[1].refuted);
    }
    {   // With 0.4 s between two looks there is just time for two.
        Crowd c(2);
        CHECK(c.run(18, 0.1, 4) == "aAbAB");
        bool lapsed = false;
        for (int i = 0; i < 40; ++i) { c.run(1, 0.1, 4); lapsed |= !c.all[0].refuted || !c.all[1].refuted; }
        CHECK(!lapsed);
    }
    {   // A slower one has no time for two. Then the worst must not be forgotten for the sake of the other one.
        Crowd c(2);
        CHECK(c.run(9, 0.0775, 6) == "aA");
        bool lapsed = false;
        for (int i = 0; i < 60; ++i) { c.run(1, 0.0775, 6); lapsed |= !c.all[0].refuted; }
        CHECK(!lapsed);
    }
    {   // Where somebody was seen another look changes nothing: the turn belongs to whom the network could not tell yet. But only for a second.
        SecondLook look;
        const Track worst = car({300, 200, 340, 232}, 30, -1, 1), other = car({300, 200, 340, 232}, 40, -1, 2);
        std::string turns;
        for (int i = 0; i < 6; ++i) {
            const Image image = Street().at(1 + 0.2 * i);
            look.remember(image, {worst, other});
            const Closeup c = i ? look.examine(image, {&worst, &other}, kLens, kNetwork) : look.examine(image, {&other}, kLens, kNetwork);
            turns += static_cast<char>('0' + c.track);
            look.answer(c.track, c.t, c.box, c.track == 2 ? field(c.box, Surface::MOVING, Surface::MOVING) : field(c.box, Surface::TREE, Surface::ROAD, 0.35f));
        }
        CHECK(turns == "211112");
    }
    {   // Somebody whose number changes all the time does not take all the turns. (The tracker keeps a number for 0.35 s at least.)
        Crowd c(1);
        c.stranger = 100;
        CHECK(c.run(9, 0.1).size() == 9 && c.all[0].refuted);
    }
}

} // namespace

int main() {
    whoComesNearerGrows();
    whatLiesOnTheRoad();
    onlyContradictionCounts();
    closeupsFitTheNetwork();
    everybodyHasATurn();
    return REPORT();
}
