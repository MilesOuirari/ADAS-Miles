#include "users.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <tuple>

namespace miles::users {
namespace {

constexpr int kSteps[kFields] = {8, 16, 32};

/// The network tells sizes as the difference to these [m].
constexpr float kLength = 4.4f, kWidth = 1.9f, kHeight = 1.6f;

constexpr float kLowestLight  = 0.35f;     ///< Score from which a traffic light is reported; a new one needs more (see world)
constexpr float kSureColour   = 0.60f;     ///< Below: colour unknown
constexpr float kSureArrow    = 0.75f;
constexpr float kSameLight    = 0.40f;     ///< Overlap from which two boxes are one light
constexpr float kHousing      = 0.70f;     ///< A larger box around a light is its housing if its score is at least this part
constexpr float kInsideLight  = 0.50f;     ///< Or this part of the smaller box lies in the larger one: the lamps without their housing

// How much the lamp has to stand out from its housing: by its colour alone, or by some colour and its brightness.
// Green is the dangerous mistake and has to be clearer.
constexpr float kColourAlone = 0.35f, kSomeColour = 0.12f, kSomeGreen = 0.18f, kBrighter = 0.25f, kGreenBrighter = 0.35f;
/// A signal in the dark: least brightness, least tint of its tenth with the most colour. White lamps have 0.35 at most, orange ones 0.55.
constexpr float kGreenShines = 180, kGreenTint = 0.5f, kRedShines = 130, kRedTint = 0.62f;
constexpr float kBlueGlow = 0.8f, kBlueCore = 0.86f, kBlue = 1.8f;      ///< Blue of a green signal relative to its green: signs have less. How much differs from camera to camera
constexpr float kRedGlow = 0.55f;          ///< At night a red light fills half of its box with this much red. Yellow ones stay below 0.53

float probability(float raw) { return 1.0f / (1.0f + std::exp(-raw)); }

/// Largest of `n` raw numbers and its probability among them.
int choose(const float* raw, int n, float& sure) {
    int best = 0;
    for (int k = 1; k < n; ++k) if (raw[k] > raw[best]) best = k;
    float sum = 0;
    for (int k = 0; k < n; ++k) sum += std::exp(raw[k] - raw[best]);
    sure = 1.0f / sum;
    return best;
}

bool finite(const Box& b) {
    return std::isfinite(b.x0) && std::isfinite(b.y0) && std::isfinite(b.x1) && std::isfinite(b.y1) && b.width() > 1 && b.height() > 1;
}

/// Box of a cell in picture pixels. Edges count from the corner of the picture, pixels from the middle of the first one.
Box place(const float* b, int column, int row, int step, const yolox::Look& look) {
    const float unit = static_cast<float>(step) * look.step;
    const float x = static_cast<float>(look.part.x) - 0.5f + (b[0] + static_cast<float>(column)) * unit;
    const float y = static_cast<float>(look.part.y) - 0.5f + (b[1] + static_cast<float>(row)) * unit;
    const float w = std::exp(b[2]) * unit, h = std::exp(b[3]) * unit;
    return {x - w / 2, y - h / 2, x + w / 2, y + h / 2};
}

} // namespace

void face(const float* f, Detection& d) {
    constexpr size_t kBins = std::tuple_size<decltype(d.facing)>::value;
    const float most = *std::max_element(f, f + kBins);
    float sum = 0;
    for (size_t k = 0; k < kBins; ++k) sum += d.facing[k] = std::exp(f[k] - most);
    if (!std::isfinite(sum)) { d.facing = {}; return; }        // damaged numbers: not known
    for (float& p : d.facing) p /= sum;
    f += kBins;
    d.length = kLength * std::exp(std::clamp(f[0], -3.0f, 2.0f));
    d.width  = kWidth * std::exp(std::clamp(f[1], -2.0f, 1.0f));
    d.height = kHeight * std::exp(std::clamp(f[2], -1.5f, 1.5f));
}

void decode(const Maps& maps, const yolox::Look& look, std::vector<Detection>& found) {
    for (int k = 0; k < kFields; ++k) {
        const float *b = maps.box[k].values, *s = maps.score[k].values, *f = maps.face[k].values;
        for (int row = 0; row < maps.box[k].rows; ++row) for (int column = 0; column < maps.box[k].columns; ++column, b += kBox, s += kScore, f += kFace) {
            const float object = probability(s[0]);
            if (!(object >= yolox::kAnyObject)) continue;
            yolox::Kinds kinds;
            for (size_t i = 0; i < kinds.size(); ++i) kinds[i] = probability(s[1 + i]);
            Detection d;
            if (!yolox::judge(object, kinds, d)) continue;
            d.box = place(b, column, row, kSteps[k], look);
            d.from_crop = look.crop;
            if (!finite(d.box)) continue;
            face(f, d);
            found.push_back(d);
        }
    }
}

void decodeLights(const Maps& maps, const yolox::Look& look, std::vector<SeenLight>& found) {
    const float *b = maps.light_box.values, *s = maps.light_score.values;
    for (int row = 0; row < maps.light_box.rows; ++row) for (int column = 0; column < maps.light_box.columns; ++column, b += kBox, s += kLight) {
        SeenLight l;
        l.score = probability(s[0]);
        if (!(l.score >= kLowestLight)) continue;
        l.box = place(b, column, row, kSteps[0], look);
        if (!finite(l.box)) continue;
        constexpr LightColour kColours[] = {LightColour::RED, LightColour::RED_YELLOW, LightColour::YELLOW, LightColour::GREEN, LightColour::OFF};
        const int c = choose(s + 1, 5, l.colour_score);
        if (l.colour_score >= kSureColour) l.colour = kColours[c];
        float sure = 0;
        const int a = choose(s + 6, 3, sure);
        if (sure >= kSureArrow) l.arrow = static_cast<int8_t>(a - 1);
        found.push_back(l);
    }
}

namespace {

bool oneLight(const Box& a, const Box& b, float least) {
    const float width = std::min(a.x1, b.x1) - std::max(a.x0, b.x0), height = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
    if (width <= 0 || height <= 0) return false;
    return yolox::overlap(a, b) > least || width * height > kInsideLight * std::min(a.width() * a.height(), b.width() * b.height());
}

} // namespace

void suppressLights(std::vector<SeenLight>& found) {
    std::sort(found.begin(), found.end(), [](const SeenLight& a, const SeenLight& b) { return a.score > b.score; });
    size_t kept = 0;
    for (const SeenLight l : found) {
        SeenLight* same = nullptr;
        for (size_t k = 0; k < kept && !same; ++k) if (oneLight(found[k].box, l.box, kSameLight)) same = &found[k];
        if (!same) { found[kept++] = l; continue; }
        const bool whole = l.box.x0 <= same->box.x0 && l.box.y0 <= same->box.y0 && l.box.x1 >= same->box.x1 && l.box.y1 >= same->box.y1;
        if (whole && l.score > kHousing * same->score) same->box = l.box;      // with its housing: that is what tells the distance
    }
    found.resize(kept);
}

void mergeLights(std::vector<SeenLight>& whole, const std::vector<SeenLight>& crop, const Part& part, float step,
                 int picture_width, int picture_height) {
    const Box inside = yolox::reliablePart(part, step, picture_width, picture_height);
    const size_t first = whole.size();
    for (const SeenLight& c : crop) {
        if (c.box.x0 < inside.x0 || c.box.y0 < inside.y0 || c.box.x1 > inside.x1 || c.box.y1 > inside.y1) continue;
        SeenLight* same = nullptr;
        float most = -1;
        for (size_t i = 0; i < first; ++i) {
            const float o = yolox::overlap(whole[i].box, c.box);
            // small boxes: one pixel more or less changes the overlap a lot
            if (o > most && oneLight(whole[i].box, c.box, 0.3f)) { most = o; same = &whole[i]; }
        }
        if (!same) { whole.push_back(c); continue; }
        const SeenLight w = *same;
        *same = c;                         // more pixels: place, colour and arrow from the enlarged view
        same->score = std::max(w.score, c.score);
        if (c.colour == LightColour::UNKNOWN) { same->colour = w.colour; same->colour_score = w.colour_score; }
    }
}

namespace {

/// How strongly a pixel has the colour, relative to its brightness.
float tint(const uint8_t* p, LightColour colour) {
    const float r = p[0], g = p[1], b = p[2], most = std::max({r, g, b, 40.0f});
    switch (colour) {
        case LightColour::GREEN:      return (g - r) / most;
        case LightColour::RED:        return (r - g) / most;
        case LightColour::RED_YELLOW: return (r - std::min(g, b)) / most;
        default:                      return (std::min(r, g) - b) / most;
    }
}

float middleOf(std::vector<float> v) {
    const size_t half = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(half), v.end());
    if (v.size() % 2) return v[half];
    return (v[half] + *std::max_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(half))) / 2;
}

float meanOfLargest(std::vector<float> v, size_t count) {
    count = std::min(count, v.size());
    std::partial_sort(v.begin(), v.begin() + static_cast<ptrdiff_t>(count), v.end(), std::greater<>());
    return std::accumulate(v.begin(), v.begin() + static_cast<ptrdiff_t>(count), 0.0f) / static_cast<float>(count);
}

bool showsLamp(const Image& image, const Box& b, LightColour colour) {
    // Only the middle of the box: at its sides the sky looks in.
    const float w = b.width(), h = b.height();
    const auto first_pixel = [](float edge) { return std::max(0, static_cast<int>(std::floor(edge + 0.5f))); };
    const auto end_pixel = [](float edge, int size) { return std::min(size, static_cast<int>(std::ceil(edge - 0.5f)) + 1); };
    const int x0 = first_pixel(b.x0 + 0.2f * w), x1 = end_pixel(b.x1 - 0.2f * w, image.width());
    const int y0 = first_pixel(b.y0 + 0.05f * h), y1 = end_pixel(b.y1 - 0.05f * h, image.height());
    const int columns = x1 - x0, rows = y1 - y0;
    if (columns < 1 || rows < 1 || columns * rows < 4) return false;
    std::vector<float> tints, bright, lamp_tints, lamp_bright, reds;
    const bool green = colour == LightColour::GREEN, yellow = colour == LightColour::YELLOW;
    const int first = green ? 2 * rows / 5 : 0, last = green || yellow ? rows : (3 * rows + 4) / 5;
    for (int row = 0; row < rows; ++row) for (int column = 0; column < columns; ++column) {
        const uint8_t* p = &image.rgb[(static_cast<size_t>(y0 + row) * static_cast<size_t>(image.width()) + static_cast<size_t>(x0 + column)) * 3];
        tints.push_back(tint(p, colour));
        bright.push_back(static_cast<float>(std::max({p[0], p[1], p[2]})) / 255.0f);
        if (yellow) reds.push_back(tint(p, LightColour::RED));
        if (row < first || row >= last) continue;
        lamp_tints.push_back(tints.back());
        lamp_bright.push_back(bright.back());
    }
    if (yellow && middleOf(reds) > kRedGlow) return false;           // the middle of a bright red lamp looks yellow
    const size_t count = std::max<size_t>(2, tints.size() / 20);
    const float usual = middleOf(tints), lamp = meanOfLargest(lamp_tints, count);
    // At night the light fills the whole box with its colour. Its middle is white then: inside a red glow that is not green.
    const float stands_out = lamp - std::clamp(usual, 0.0f, 0.3f);
    if (stands_out >= kColourAlone) return true;
    return stands_out >= (green ? kSomeGreen : kSomeColour) && meanOfLargest(lamp_bright, count) - middleOf(bright) >= (green ? kGreenBrighter : kBrighter);
}

/// By night a signal is the brightest thing in its box and gives everything around it its colour. The green of signals is
/// bluish by law, so that everybody can tell it from red; the green of signs, which shine in our headlights, is not.
bool shines(const Image& image, const Box& b, LightColour colour) {
    const int x0 = std::max(0, static_cast<int>(b.x0)), x1 = std::min(image.width(), static_cast<int>(std::ceil(b.x1)));
    const int y0 = std::max(0, static_cast<int>(b.y0)), y1 = std::min(image.height(), static_cast<int>(std::ceil(b.y1)));
    if (x1 - x0 < 2 || y1 - y0 < 2) return false;
    const bool green = colour == LightColour::GREEN;
    struct Pixel { float bright, green, blue; };
    std::vector<Pixel> all;
    std::vector<float> tints;
    float glow_green = 0, glow_blue = 0;
    for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        const uint8_t* p = &image.rgb[(static_cast<size_t>(y) * static_cast<size_t>(image.width()) + static_cast<size_t>(x)) * 3];
        all.push_back({static_cast<float>(std::max({p[0], p[1], p[2]})), static_cast<float>(p[1]), static_cast<float>(p[2])});
        tints.push_back(tint(p, green ? LightColour::GREEN : LightColour::RED));
        if (tints.back() > kColourAlone) { glow_green += p[1]; glow_blue += p[2]; }
    }
    const size_t few = std::max<size_t>(2, all.size() / 40);
    std::partial_sort(all.begin(), all.begin() + static_cast<ptrdiff_t>(few), all.end(), [](const Pixel& a, const Pixel& c) { return a.bright > c.bright; });
    Pixel core{0, 0, 0};
    for (size_t i = 0; i < few; ++i) { core.bright += all[i].bright; core.green += all[i].green; core.blue += all[i].blue; }
    const float strongest = meanOfLargest(tints, std::max<size_t>(2, tints.size() / 10)), bright = core.bright / static_cast<float>(few);
    if (!green) return bright >= kRedShines && strongest >= kRedTint;
    return bright >= kGreenShines && strongest >= kGreenTint && core.blue >= kBlueCore * core.green && glow_blue >= kBlueGlow * glow_green && glow_blue <= kBlue * glow_green;
}

} // namespace

void checkColours(const Image& image, std::vector<SeenLight>& lights, bool dark) {
    if (image.rgb.size() < static_cast<size_t>(image.width()) * static_cast<size_t>(image.height()) * 3) return;
    for (SeenLight& l : lights) {
        l.dark = dark;
        if (l.colour == LightColour::UNKNOWN || l.colour == LightColour::OFF) continue;
        // The middle of a bright red lamp looks yellow, what glows around it does not.
        if (dark && l.colour == LightColour::YELLOW && !showsLamp(image, l.box, l.colour)) l.colour = LightColour::RED;
        if (showsLamp(image, l.box, l.colour) && (!dark || l.colour == LightColour::YELLOW || shines(image, l.box, l.colour))) continue;
        l.colour = LightColour::UNKNOWN;
        l.colour_score = 0;
    }
}

} // namespace miles::users
