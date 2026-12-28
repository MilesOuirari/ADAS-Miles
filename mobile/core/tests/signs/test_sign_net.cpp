#include "check.hpp"
#include "../../src/signs/sign_net.hpp"
#include "../../src/signs/view.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace miles;

namespace {

std::string here() {
    const std::string f = __FILE__;
    return f.substr(0, f.find_last_of("/\\") + 1);
}

Image picture(int w, int h) {
    Image m;
    m.cam = {w, h, 900, 900, 0.5f * static_cast<float>(w - 1), 0.5f * static_cast<float>(h - 1)};
    m.rgb.assign(static_cast<size_t>(w * h * 3), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &m.rgb[static_cast<size_t>(3 * (y * w + x))];
            p[0] = static_cast<uint8_t>(2 * x);          // red rises to the right, green downwards
            p[1] = static_cast<uint8_t>(3 * y);
            p[2] = 77;
        }
    }
    return m;
}

void views() {
    const Image m = picture(100, 60);
    std::vector<float> v(3 * 16 * 8);
    // Twice enlarged, starting at x = 10, y = 20: pixel (i, j) looks at 10 + (i + 0.5) / 2.
    cutView(m, 10, 20, 0.5f, 16, 8, v.data());
    NEAR(v[0], 2 * 10.25, 1e-3);
    NEAR(v[3 * 5], 2 * 12.75, 1e-3);
    NEAR(v[3 * 3 * 16 + 1], 3 * 21.75, 1e-3);
    NEAR(v[3 * 50 + 2], 77, 1e-3);
    // Three times smaller: the mean of 3 x 3 pixels.
    cutView(m, 10, 3, 3.0f, 16, 8, v.data());
    NEAR(v[3 * 2], 2 * 17.5, 1e-3);
    NEAR(v[3 * 16 + 1], 3 * 7.5, 1e-3);
    // Outside the picture the border goes on.
    cutView(m, -50, -50, 1.0f, 16, 8, v.data());
    NEAR(v[0], 0, 1e-3);
    cutView(m, 500, 500, 1.0f, 16, 8, v.data());
    NEAR(v[0], 2 * 99, 1e-3);
    NEAR(v[1], 3 * 59, 1e-3);

    // 20 x 10 pixels into lines of 30.
    std::vector<float> r(3 * 30 * 10, -1);
    copyPart(m, 4, 5, 1, 20, 10, r.data(), 30);
    NEAR(r[3 * 3], 2 * 7, 1e-3);
    NEAR(r[3 * 2 * 30 + 1], 21, 1e-3);
    CHECK(r[3 * 20] == -1);
    copyPart(m, 4, 5, 4, 20, 10, r.data(), 30);
    NEAR(r[3 * 3], 2 * 17.5, 1e-3);
    NEAR(r[3 * 2 * 30 + 1], 3 * 14.5, 1e-3);
}

void wrongModels() {
    SignNet net;
    CHECK(!net.loaded());
    CHECK(!net.load(here() + "no_such_file.tflite", 1));
    CHECK(!net.load(here() + "../vision/blocks.tflite", 1));       // other networks
    CHECK(!net.load(here() + "../vision/wrong.tflite", 1));
    CHECK(!net.load(here() + "test_sign_net.cpp", 1));
    CHECK(!net.loaded());
    std::vector<Disc> found{{1, 2, 3, 4}};
    std::vector<Reading> readings(2);
    net.find(picture(640, 480), 0, 400, found);
    std::vector<Disc> one{{100, 100, 20, 1}};
    net.read(picture(640, 480), one, readings);
    CHECK(found.empty() && readings.empty());
}

/// All three files are needed.
void missingPart() {
    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / ("miles_signs_" + std::to_string(std::random_device{}()));
    fs::create_directory(folder);
    const std::string last = "signs_board.tflite";
    SignNet net;
    for (const std::string& name : {std::string("signs.tflite"), std::string("signs_read.tflite"), last}) {
        fs::copy_file(here() + "../../../models/bundled/" + name, folder / name);
        CHECK(net.load((folder / "signs.tflite").string(), 1) == (name == last) && net.loaded() == (name == last));
    }
    fs::remove_all(folder);
}

void anyPicture() {
    SignNet net;
    CHECK(net.load(here() + "../../../models/bundled/signs.tflite", 1));
    CHECK(net.loaded());
    std::vector<Disc> found;
    std::vector<Reading> readings;
    const int sizes[][2] = {{64, 64}, {200, 700}, {1280, 720}, {1279, 719}, {1920, 1080}, {3000, 500}, {5000, 2000}};
    for (const auto& s : sizes) {
        const Image m = picture(s[0], s[1]);
        net.find(m, -20, 5000, found);
        CHECK(found.size() <= 16);
        for (const Disc& d : found) CHECK(d.x > -20 && d.x < static_cast<float>(s[0] + 20) && d.d > 0 && d.score >= 0.4f);
        net.find(m, s[1] - 10, 200, found);              // nothing left to search
        CHECK(found.empty());
    }
    const Image m = picture(640, 480);
    std::vector<Disc> discs;
    net.read(m, discs, readings);
    CHECK(readings.empty());
    discs = {{-500, -500, 1, 1}, {320, 240, 40, 1, 60}, {320, 240, 4000, 1}, {639, 479, 30, 1}, {-500, 900, 1, 1, 1}};
    net.read(m, discs, readings);
    CHECK(readings.size() == 5 && discs.size() == 5);
    for (const Disc& d : discs) CHECK(std::isfinite(d.x + d.y) && d.d > 0);
    for (size_t i = 0; i < 5; ++i) {
        const auto& p = readings[i].sign;                        // every kind of sign has its own answers
        CHECK(discs[i].board() == (i == 1 || i == 4));
        for (size_t c = 0; c < kOtherClass; ++c) CHECK(p[c] == 0 || (c == kTownClass || c == kTownEndClass) == discs[i].board());
    }
    for (const Reading& r : readings) {
        float a = 0, b = 0;
        for (float p : r.sign) a += p;
        for (float p : r.plate) b += p;
        NEAR(a, 1, 1e-3);
        NEAR(b, 1, 1e-3);
    }
    CHECK(!net.load(here() + "no_such_file.tflite", 1));           // the old one must not go on
    CHECK(!net.loaded());
}

struct Drawing {
    int                  wide = 0, high = 0;
    std::vector<uint8_t> rgb;
    explicit Drawing(const std::string& name) {
        std::ifstream f(here() + name, std::ios::binary);
        std::string magic;
        int most = 0;
        f >> magic >> wide >> high >> most;
        f.get();
        rgb.resize(static_cast<size_t>(wide * high * 3));
        f.read(reinterpret_cast<char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
        CHECK(f.good() && wide > 0 && high > 0);
    }
};

/// The end of a diversion is a crossed out word without anything above it.
void lowerHalfOnly() {
    const Drawing board("town_end.ppm");
    SignNet net;
    CHECK(net.load(here() + "../../../models/bundled/signs.tflite", 1));
    enum Upper { YELLOW, WHITE, NOTHING };
    const auto endOfTown = [&](Upper upper, const std::array<uint8_t, 3>& behind, int width = 640) {
        Image m = picture(width, 480);
        const int left = (width - board.wide) / 2;
        for (size_t i = 0; i < m.rgb.size(); ++i) m.rgb[i] = behind[i % 3];
        for (int j = upper == NOTHING ? board.high / 2 : 0; j < board.high; ++j) for (int i = 0; i < board.wide; ++i) {
            const uint8_t* from = &board.rgb[static_cast<size_t>(3 * (j * board.wide + i))];
            uint8_t* to = &m.rgb[static_cast<size_t>(3 * ((200 + j) * width + left + i))];
            const bool white = upper == WHITE && j < board.high / 2 && from[0] > 200;
            for (int c = 0; c < 3; ++c) to[c] = white ? uint8_t{235} : from[c];
        }
        const float w = static_cast<float>(board.wide), h = static_cast<float>(board.high);
        std::vector<Disc> one{{static_cast<float>(left) + 0.5f * w, 200 + 0.5f * h, h, 1, w}};
        std::vector<Reading> readings;
        net.read(m, one, readings);
        NEAR(readings[0].sign[kTownEndClass] + readings[0].sign[kTownClass] + readings[0].sign[kOtherClass], 1, 1e-3);
        return readings[0].sign[kTownEndClass];
    };
    for (const std::array<uint8_t, 3>& behind : {std::array<uint8_t, 3>{60, 80, 40}, {110, 110, 110}, {120, 160, 220}}) {
        CHECK(endOfTown(YELLOW, behind) > 0.9f);
        if (behind[2] < 200) CHECK(endOfTown(WHITE, behind) > 0.9f);          // white in front of a bright sky cannot be told
        CHECK(endOfTown(NOTHING, behind) < 0.3f);
        CHECK(endOfTown(YELLOW, behind, board.wide + 20) > 0.9f);            // nothing beside it to compare with
    }
    // A yellowish wall looks like the upper half, only the comparison of colours tells that it goes on beside the sign.
    for (const std::array<uint8_t, 3>& wall : {std::array<uint8_t, 3>{240, 220, 120}, {200, 160, 60}}) CHECK(endOfTown(NOTHING, wall) == 0);
}

/// The same sign in its real shape. In front of a wall or a tree that is just as wide, the colours beside the corners tell
/// nothing: there the network has to know the sign. The finder gives a frame as high as the end of a town.
void endOfDiversion() {
    const Drawing sign("diversion_end.ppm");
    SignNet net;
    CHECK(net.load(here() + "../../../models/bundled/signs.tflite", 1));
    constexpr int kLeft = 248, kTop = 200;
    using Colour = std::array<uint8_t, 3>;
    const Colour scenes[][2] = {{{150, 110, 90}, {120, 160, 220}}, {{130, 130, 125}, {60, 80, 40}}, {{190, 185, 175}, {90, 110, 150}}};
    for (const auto& [wall, around] : scenes) for (const int wider : {0, 20}) {
        Image m = picture(640, 480);
        for (int y = 0; y < 480; ++y) for (int x = 0; x < 640; ++x) {
            const Colour& c = x >= kLeft - wider && x < kLeft + sign.wide + wider ? wall : around;
            std::copy(c.begin(), c.end(), m.rgb.begin() + 3 * (y * 640 + x));
        }
        for (int j = 0; j < sign.high; ++j) {
            const auto from = sign.rgb.begin() + 3 * j * sign.wide;
            std::copy(from, from + 3 * sign.wide, m.rgb.begin() + 3 * ((kTop + j) * 640 + kLeft));
        }
        const float w = static_cast<float>(sign.wide), high = 0.63f * w;
        std::vector<Disc> one{{kLeft + 0.5f * w, static_cast<float>(kTop + sign.high) - 0.5f * high, high, 1, w}};
        std::vector<Reading> readings;
        net.read(m, one, readings);
        CHECK(readings[0].sign[kOtherClass] > 0.5f);
    }
}

/// The finder often takes the whole white board at the end of a zone for the sign. The reader has to find the ring on it.
void ringOfAZone() {
    struct Board { const char* name; float x, y, d; int smallest; };        // place of the ring in the drawing [px]
    SignNet net;
    CHECK(net.load(here() + "../../../models/bundled/signs.tflite", 1));
    for (const Board& b : {Board{"zone_end.ppm", 61.0f, 45.7f, 73.0f, 4}, Board{"zone_end_20.ppm", 60.0f, 49.3f, 85.7f, 3}}) {
        const Drawing art(b.name);
        for (int k = 1; k <= b.smallest; ++k) for (const uint8_t behind : {uint8_t{60}, uint8_t{120}, uint8_t{190}}) {
            Image m = picture(640, 480);
            std::fill(m.rgb.begin(), m.rgb.end(), behind);
            const int side = art.wide / k;
            for (int j = 0; j < side; ++j) for (int i = 0; i < side; ++i) for (int c = 0; c < 3; ++c) {
                int sum = 0;
                for (int q = 0; q < k * k; ++q) sum += art.rgb[static_cast<size_t>(3 * ((k * j + q / k) * art.wide + k * i + q % k) + c)];
                m.rgb[static_cast<size_t>(3 * ((200 + j) * 640 + 300 + i) + c)] = static_cast<uint8_t>(sum / (k * k));
            }
            const float half = 0.5f * static_cast<float>(side), s = 1.0f / static_cast<float>(k);
            for (const float reach : {1.0f, 1.5f}) {                            // half as large again: that takes the third look
                std::vector<Disc> one{{300 + half, 200 + half, reach * 2 * half, 1}};
                std::vector<Reading> readings;
                net.read(m, one, readings);
                CHECK(readings[0].sign[kEndClass] > 0.5f);
                NEAR(one[0].x, 300 + s * b.x, 0.1 * s * b.d + 0.5);
                NEAR(one[0].y, 200 + s * b.y, 0.1 * s * b.d + 0.5);
                NEAR(one[0].d, s * b.d, 0.15 * s * b.d);
            }
        }
    }
}

/// The finder looks through windows: a sign on their border must be found once and at the right place.
void borders(const std::string& drawing) {
    const Drawing art(drawing);
    const int wide = art.wide, high = art.high;

    SignNet net;
    CHECK(net.load(here() + "../../../models/bundled/signs.tflite", 1));
    std::vector<Disc> found;
    std::vector<Reading> readings;
    constexpr int kWidth = 1580, kHeight = 832;           // 2 x 3 windows with borders at x = 790, y = 352 and 560
    for (const int y : {100, 340, 352, 416, 560, 740}) for (const int x : {60, 640, 778, 790, 802, 1290, 1500}) {
        Image m = picture(kWidth, kHeight);
        std::fill(m.rgb.begin(), m.rgb.end(), uint8_t{110});
        for (int j = 0; j < high / 2; ++j) for (int i = 0; i < wide / 2; ++i) for (int c = 0; c < 3; ++c) {
            const auto at = [&](int a, int b) { return static_cast<int>(art.rgb[static_cast<size_t>(3 * (b * wide + a) + c)]); };
            const int sum = at(2 * i, 2 * j) + at(2 * i + 1, 2 * j) + at(2 * i, 2 * j + 1) + at(2 * i + 1, 2 * j + 1);
            m.rgb[static_cast<size_t>(3 * ((y - high / 4 + j) * kWidth + x - wide / 4 + i) + c)] = static_cast<uint8_t>(sum / 4);
        }
        net.find(m, 0, kHeight, found);
        CHECK(found.size() == 1);
        if (found.empty()) continue;
        CHECK(found[0].board() == (wide != high));
        NEAR(found[0].x, x - 0.5, found[0].board() ? 4 : 2.5);
        NEAR(found[0].y, y - 0.5, found[0].board() ? 4 : 2.5);
        found = {{found[0].x, found[0].y, 0.4f * static_cast<float>(high), 1, wide == high ? 0.0f : 0.4f * static_cast<float>(wide)}};
        net.read(m, found, readings);                     // the size was a fifth too small
        NEAR(found[0].board() ? found[0].w : found[0].d, wide / 2, 0.03 * wide);
        CHECK(readings[0].sign[wide == high ? 5 : kTownClass] > 0.9f);
    }
}

} // namespace

int main() {
    views();
    wrongModels();
    missingPart();
    anyPicture();
    lowerHalfOnly();
    endOfDiversion();
    ringOfAZone();
    borders("limit_50.ppm");
    borders("town.ppm");
    return REPORT();
}
