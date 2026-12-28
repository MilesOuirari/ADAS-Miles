#include "second_look.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace miles {
namespace {

constexpr double kBack[]     = {0.3, 0.5, 0.8};   ///< Growth is measured against pictures this old [s]
constexpr double kBackAbout  = 0.11;       ///< or this much older or younger [s]
constexpr float  kFarthest   = 120.0f;     ///< [m]
constexpr float  kBeside     = 12.0f;      ///< Further to the side nobody gets in our way within a moment [m]
constexpr int    kSamples    = 48;         ///< Across a vehicle: more shows nothing new
constexpr float  kAround     = 0.6f;       ///< The earlier picture is searched this far around the box, share of its size
constexpr double kMeasureAgain = 0.09;     ///< A second growth right after the first tells nothing new [s]
constexpr int    kAtOnce     = 2;          ///< Vehicles whose growth is measured in one picture
constexpr float  kPlainGrowth = 1.10f;     ///< Growth that must be claimed: less gets lost in the noise
constexpr float  kFits       = 0.80f;      ///< Correlation from which the two pictures show the same
constexpr float  kBetter     = 0.02f;      ///< and how much better one growth must fit than the other

constexpr float  kInView     = 0.13f;      ///< Share of the closeup that the vehicle fills
constexpr float  kLeastView  = 0.2f;       ///< Width of a closeup, share of the picture: more enlargement shows nothing new
constexpr double kAskAgain   = 0.19;       ///< [s]
constexpr float  kFoot       = 0.3f;       ///< Lower part of the box, where wheels and bumper are
constexpr float  kFootRoad   = 0.90f;      ///< Share of road there
constexpr float  kAllRoad    = 0.45f;      ///< and in the whole box, whose upper edge often reaches over the road, from which nothing stands on it
constexpr float  kSomebody   = 0.30f;      ///< Share of vehicles and people in the whole box from which somebody does
constexpr int    kFewest     = 12;         ///< Spots of the field in the lower part: with fewer it is too small to tell
constexpr int    kSureRoad   = 64;         ///< Of 255: a chip that gives nothing but zeros means every surface alike, and the first of them is road

constexpr double kKeeps      = 1.0;        ///< An answer counts this long [s]
constexpr size_t kGroundSaid = 3, kGrowthSaid = 6;               ///< The newest answers count
constexpr int    kMajority   = 2;          ///< So many more of them must contradict than agree. Then the doubt stays until they are even

bool isVehicle(ObjClass c) { return c == ObjClass::CAR || c == ObjClass::TRUCK || c == ObjClass::BUS; }

} // namespace

SecondLook::Known* SecondLook::find(uint32_t track) {
    for (Known& k : known_) if (k.track == track) return &k;
    return nullptr;
}

void SecondLook::remember(const Image& image, const std::vector<Track>& tracks) {
    for (const Track& o : tracks) {
        if (!isVehicle(o.cls) || o.unseen > 0 || o.x > kFarthest || std::fabs(o.y) > kBeside) continue;
        Known* k = find(o.id);
        if (!k) { known_.push_back(Known()); k = &known_.back(); k->track = o.id; }
        k->seen = image.t;
        Patch p = cutOut(image, o.box, 0, kSamples);
        if (p.empty()) continue;
        k->looks.push_back(std::move(p));
        while (k->looks.front().t < image.t - kBack[2] - kBackAbout) k->looks.pop_front();
    }
    const Time now = image.t;
    known_.erase(std::remove_if(known_.begin(), known_.end(), [now](const Known& k) { return now - k.seen > 2 || now < k.seen; }), known_.end());
}

Closeup SecondLook::examine(const Image& image, const std::vector<const Track*>& alarming, float lens_to_bumper) {
    Closeup c;
    const int w = image.width(), h = image.height();
    int measured = 0;
    for (const Track* o : alarming) {
        Known* k = isVehicle(o->cls) && o->unseen <= 0 ? find(o->id) : nullptr;
        if (!k) continue;
        const bool due = measured < kAtOnce && image.t >= k->measured + kMeasureAgain;
        const Patch now = due ? cutOut(image, o->box, kAround, kSamples) : Patch();
        if (due) { ++measured; k->measured = image.t; }
        int sum = 0;
        for (const double back : kBack) {
            if (now.empty() || std::abs(sum) > 1) break;             // two that say the same are enough
            const Patch* before = nullptr;
            double best = kBackAbout;
            for (const Patch& p : k->looks) if (const double off = std::fabs(image.t - back - p.t); off < best) { best = off; before = &p; }
            if (!before) continue;
            const float claimed = 1 - o->vx * static_cast<float>(image.t - before->t) / (std::max(0.0f, o->x) + lens_to_bumper);
            const Word word = nears(*before, now, claimed);
            sum += word == Word::YES ? 1 : word == Word::NO ? -1 : 0;
            say(k->growth, image.t, word, kGrowthSaid);
        }

        if (c.track || image.t < k->asked + kAskAgain) continue;
        // Shaped like the input of the network, and inside the picture.
        const float side = std::max(o->box.width(), o->box.height());
        const int cw = static_cast<int>(std::clamp(side / kInView, kLeastView * static_cast<float>(w), static_cast<float>(w))), ch = std::min(cw * 3 / 5, h);
        const int x0 = std::clamp(static_cast<int>((o->box.x0 + o->box.x1 - static_cast<float>(cw)) / 2), 0, w - cw);
        const int y0 = std::clamp(static_cast<int>((o->box.y0 + o->box.y1 - static_cast<float>(ch)) / 2), 0, h - ch);
        if (cw < 32 || ch < 32 || image.rgb.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 3) continue;
        k->asked = image.t;
        c.track = o->id;
        c.t = image.t;
        c.box = {o->box.x0 - static_cast<float>(x0), o->box.y0 - static_cast<float>(y0), o->box.x1 - static_cast<float>(x0), o->box.y1 - static_cast<float>(y0)};
        c.cut.t = image.t;
        c.cut.cam = image.cam;
        c.cut.cam.width = cw;
        c.cut.cam.height = ch;
        c.cut.cam.cx -= static_cast<float>(x0);
        c.cut.cam.cy -= static_cast<float>(y0);
        const size_t row = static_cast<size_t>(cw) * 3;
        c.cut.rgb.resize(row * static_cast<size_t>(ch));
        for (int y = 0; y < ch; ++y)
            std::copy_n(&image.rgb[(static_cast<size_t>(y0 + y) * static_cast<size_t>(w) + static_cast<size_t>(x0)) * 3], row, &c.cut.rgb[static_cast<size_t>(y) * row]);
    }
    return c;
}

void SecondLook::answer(uint32_t track, Time t, const Box& box, const SceneLook& look) {
    if (Known* k = find(track)) say(k->ground, t, stands(look, box), kGroundSaid);
}

void SecondLook::judge(Time t, std::vector<Track>& tracks) {
    for (Known& k : known_) {
        k.lies = against(k.ground, t, k.lies);
        k.stays = against(k.growth, t, k.stays);
        for (Track& o : tracks) if (o.id == k.track) o.refuted = k.lies || k.stays;
    }
}

SecondLook::Word SecondLook::stands(const SceneLook& look, const Box& box) {
    if (look.columns < 1 || look.rows < 1) return Word::NONE;
    const size_t spots = static_cast<size_t>(look.columns) * static_cast<size_t>(look.rows);
    if (look.surface.size() < spots || look.score.size() < spots) return Word::NONE;
    const float cw = look.area.width() / static_cast<float>(look.columns), ch = look.area.height() / static_cast<float>(look.rows);
    const float foot = box.y1 - kFoot * box.height();
    int all = 0, all_road = 0, somebody = 0, low = 0, low_road = 0;
    for (int r = 0; r < look.rows; ++r) for (int c = 0; c < look.columns; ++c) {
        const float x = look.area.x0 + (static_cast<float>(c) + 0.5f) * cw, y = look.area.y0 + (static_cast<float>(r) + 0.5f) * ch;
        if (x < box.x0 || x > box.x1 || y < box.y0 || y > box.y1) continue;
        const size_t i = static_cast<size_t>(r * look.columns + c);
        const Surface s = static_cast<Surface>(look.surface[i]);
        const bool road = look.score[i] >= kSureRoad && (s == Surface::ROAD || s == Surface::MARKING || s == Surface::CROSSING);
        ++all;
        all_road += road;
        somebody += s == Surface::MOVING;
        if (y > foot) { ++low; low_road += road; }
    }
    if (low < kFewest) return Word::NONE;
    const float whole = static_cast<float>(all);
    if (static_cast<float>(somebody) >= kSomebody * whole) return Word::YES;
    return static_cast<float>(low_road) >= kFootRoad * static_cast<float>(low) && static_cast<float>(all_road) >= kAllRoad * whole ? Word::NO : Word::NONE;
}

SecondLook::Word SecondLook::nears(const Patch& before, const Patch& now, float claimed) {
    if (!(claimed >= kPlainGrowth)) return Word::NONE;
    const Growth g = growth(before, now, claimed);
    if (std::max(g.same, g.claimed) < kFits || std::fabs(g.same - g.claimed) < kBetter) return Word::NONE;
    return g.same > g.claimed ? Word::NO : Word::YES;
}

void SecondLook::say(std::deque<Said>& all, Time t, Word word, size_t keep) {
    if (word == Word::NONE) return;
    all.push_back({t, word == Word::NO});
    while (all.size() > keep) all.pop_front();
}

bool SecondLook::against(const std::deque<Said>& all, Time t, bool already) {
    int sum = 0;
    for (const Said& s : all) if (t - s.t < kKeeps) sum += s.no ? 1 : -1;
    return sum >= (already ? 1 : kMajority);
}

} // namespace miles
