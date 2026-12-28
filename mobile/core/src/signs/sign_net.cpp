#include "sign_net.hpp"
#include "miles/log.hpp"
#include "miles/net.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

// These numbers belong to the training: models/signs/nets.py.
constexpr int   kStride = 8;                    // picture pixels per answer of the finder
constexpr int   kSignSize = 40;
constexpr float kSignView = 1.25f;              // width of the view in sign diameters
constexpr int   kPlateWidth = 64, kPlateHeight = 48;
constexpr float kPlateView = 1.3f;
constexpr int   kBoardStride = 16;
constexpr int   kBoardWidth = 64, kBoardHeight = 48;
constexpr float kBoardView = 1.25f;             // width of the view in widths of the board
constexpr size_t kRoundClasses = kEndClass + 2, kBoardClasses = 3;        // limits, end, else; town, its end, else

constexpr float  kFound = 0.40f;                // low, because the reader rejects what the finder takes for a sign by mistake
constexpr size_t kMost = 12;                    // round signs read per picture
constexpr float  kBoardFound = 0.40f;
constexpr size_t kMostBoards = 4;
constexpr int    kFineWidth = 1280;             // wider pictures are reduced
constexpr float  kMostOff = 0.35f;              // largest correction, in diameters or widths
constexpr float  kLookAgain = 0.05f;            // a sign that was further off than this is read again

// The finder has one size for all pictures and is moved over them. An answer about a round sign depends on up to 60
// pixels around it. One about a town sign on up to 122, but it learned to do with less at the borders of pictures.
constexpr int   kWindowRows = 416, kWindowColumns = 1280, kBorder = 64;
constexpr float kNothing = 128;                 // gray; the finder sees it as the zeros beside a picture

/// First pixels of the windows that cover `length` pixels.
std::vector<int> windows(int length, int window) {
    std::vector<int> first;
    for (int at = 0;; at += window - 2 * kBorder) {
        if (at + window >= length) {
            first.push_back(std::max(0, (length - window + kBoardStride - 1) / kBoardStride * kBoardStride));
            return first;
        }
        first.push_back(at);
    }
}

/// Cells for which window `k` answers: neighbours share their overlap.
std::pair<int, int> cellsOf(const std::vector<int>& first, size_t k, int window, int stride, int cells) {
    const auto border = [&](size_t next) { return (first[next - 1] + window + first[next]) / 2 / stride; };
    return {k == 0 ? 0 : border(k), k + 1 == first.size() ? cells : border(k + 1)};
}

bool same(const std::vector<NetMap>& have, const std::vector<NetMap>& want) {
    return have.size() == want.size() && std::all_of(want.begin(), want.end(), [&](const NetMap& w) {
        return std::any_of(have.begin(), have.end(), [&](const NetMap& h) {
            return h.name == w.name && h.rows == w.rows && h.columns == w.columns && h.channels == w.channels;
        });
    });
}

/// The network at `path`, not loaded if it is another one than expected.
Net open(const std::string& path, int threads, const std::vector<NetMap>& in, const std::vector<NetMap>& out) {
    Net net;
    if (!net.open(path, threads) || (same(net.inputs(), in) && same(net.outputs(), out))) return net;
    logError("signs: %s is not a network for signs", path.c_str());
    return {};
}

/// One answer of the finder for every stride x stride pixels: the score and `channels` - 1 other numbers.
struct Cells {
    int                stride, channels;
    int                cols = 0, lines = 0;
    std::vector<float> data{};

    void resize(int width, int height) {
        cols = (width + stride - 1) / stride;
        lines = (height + stride - 1) / stride;
        data.resize(static_cast<size_t>(cols) * static_cast<size_t>(lines) * static_cast<size_t>(channels));
    }
    const float* at(int i, int j) const { return &data[static_cast<size_t>(j * cols + i) * static_cast<size_t>(channels)]; }
    /// Picture position of a place in cells.
    float place(float cells) const { return cells * static_cast<float>(stride) + 0.5f * static_cast<float>(stride - 1); }

    /// Calls `each(column, line, cell, score)` for every local maximum above the probability `least`.
    template <class Each>
    void eachSpot(float least, Each each) const {
        const float limit = std::log(least / (1 - least));
        for (int j = 0; j < lines; ++j) {
            for (int i = 0; i < cols; ++i) {
                const float s = *at(i, j);
                if (!(s > limit)) continue;
                bool top = true;
                for (int y = std::max(0, j - 1); y <= std::min(lines - 1, j + 1) && top; ++y)
                    for (int x = std::max(0, i - 1); x <= std::min(cols - 1, i + 1); ++x) top = top && *at(x, y) <= s;
                if (top) each(static_cast<float>(i), static_cast<float>(j), at(i, j), 1 / (1 + std::exp(-s)));
            }
        }
    }
};

/// Strongest first, at most `most`, one per sign: large signs can cause two spots.
void keepBest(std::vector<Disc>& found, size_t most) {
    std::sort(found.begin(), found.end(), [](const Disc& a, const Disc& b) { return a.score > b.score; });
    size_t kept = 0;
    for (const Disc& d : found) {
        const bool same = std::any_of(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(kept), [&](const Disc& k) {
            return std::hypot(k.x - d.x, k.y - d.y) < 0.5f * std::max(k.d, d.d);
        });
        if (!same) found[kept++] = d;
        if (kept == most) break;
    }
    found.resize(kept);
}

/// The end of a diversion, "Umleitung" crossed out, looks like the lower half of the end of a town. Then the upper
/// corners of the board look like what is beside them, not like the lower corners. The upper half of a town sign may
/// be white, so the difference has to be clear.
bool upperHalfMissing(const Image& image, const Disc& board) {
    const float up = 0.26f * board.d;
    const auto colour = [&](float x, float y) {
        std::array<float, 3> mean{};
        cutView(image, x - 0.5f * up, y - 0.5f * up, up, 1, 1, mean.data());
        return mean;
    };
    const auto apart = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    };
    bool compared = false;
    for (const float side : {-board.w, board.w}) {
        const float next = board.x + 0.7f * side;
        if (next < 0 || next >= static_cast<float>(image.width())) continue;
        const auto corner = colour(board.x + 0.38f * side, board.y - up);
        const auto below = colour(board.x + 0.38f * side, board.y + up);
        if (apart(corner, colour(next, board.y - up)) >= 0.6f * apart(corner, below)) return false;
        compared = true;
    }
    return compared;
}

} // namespace

struct SignNet::Impl {
    Net   finder, reader, board_reader;
    Cells spots{kStride, 4};                    // score, x, y, size
    Cells boards{kBoardStride, 5};              // score, x, y, width, height

    bool loaded() const { return finder.loaded() && reader.loaded() && board_reader.loaded(); }
    /// Fills `spots` and `boards` for a part of the picture with width x height pixels after the reduction.
    bool search(const Image& image, int first_row, int reduce, int width, int height);
    /// Reads a sign, corrects its disc and gives how far it was off.
    float readOne(const Image& image, Disc& disc, Reading& reading);
};

SignNet::SignNet() : impl_(std::make_unique<Impl>()) {}
SignNet::~SignNet() = default;

bool SignNet::loaded() const { return impl_->loaded(); }

bool SignNet::load(const std::string& path, int threads) {
    impl_ = std::make_unique<Impl>();
    const size_t dot = path.rfind(".tflite");
    if (dot == std::string::npos) return false;
    const std::string name = path.substr(0, dot);
    Impl& m = *impl_;
    m.finder = open(path, std::clamp(threads, 1, 4), {{"picture", kWindowRows, kWindowColumns, 3}},
                    {{"spots", kWindowRows / kStride, kWindowColumns / kStride, m.spots.channels},
                     {"board_spots", kWindowRows / kBoardStride, kWindowColumns / kBoardStride, m.boards.channels}});
    if (!m.finder.loaded()) return false;
    m.reader = open(name + "_read.tflite", 1, {{"sign", kSignSize, kSignSize, 3}, {"plate", kPlateHeight, kPlateWidth, 3}},
                    {{"sign_class", 1, 1, static_cast<int>(kRoundClasses)}, {"plate_class", 1, 1, static_cast<int>(PLATE_COUNT)}, {"sign_fit", 1, 1, 3}});
    if (!m.reader.loaded()) return false;
    m.board_reader = open(name + "_board.tflite", 1, {{"board", kBoardHeight, kBoardWidth, 3}},
                          {{"board_class", 1, 1, static_cast<int>(kBoardClasses)}, {"board_fit", 1, 1, 4}});
    return m.loaded();
}

bool SignNet::Impl::search(const Image& image, int first_row, int reduce, int width, int height) {
    spots.resize(width, height);
    boards.resize(width, height);
    const auto down = windows(height, kWindowRows), across = windows(width, kWindowColumns);
    // The window may show more of the picture than is searched.
    const int  h = std::min((image.height() - first_row) / reduce - down.back(), kWindowRows);
    const int  w = std::min(image.width() / reduce - across.back(), kWindowColumns);
    for (size_t r = 0; r < down.size(); ++r) for (size_t c = 0; c < across.size(); ++c) {
        float* in = finder.in(0);
        std::fill(in, in + finder.inputs()[0].size(), kNothing);
        copyPart(image, across[c] * reduce, first_row + down[r] * reduce, reduce, w, h, in, kWindowColumns);
        if (!finder.run()) return false;
        for (Cells* to : {&spots, &boards}) {
            const float* out = finder.out(finder.output(to == &spots ? "spots" : "board_spots"));
            const auto [top, bottom] = cellsOf(down, r, kWindowRows, to->stride, to->lines);
            const auto [left, right] = cellsOf(across, c, kWindowColumns, to->stride, to->cols);
            for (int j = top; j < bottom; ++j) {
                const float* from = out + to->channels * ((j - down[r] / to->stride) * (kWindowColumns / to->stride) + left - across[c] / to->stride);
                std::copy(from, from + to->channels * (right - left), to->data.begin() + to->channels * (j * to->cols + left));
            }
        }
    }
    return true;
}

void SignNet::find(const Image& image, int first_row, int rows, std::vector<Disc>& found) {
    found.clear();
    if (!loaded()) return;
    const int reduce = std::max(1, (image.width() + kFineWidth / 4) / kFineWidth);
    const int first = std::clamp(first_row, 0, image.height());
    const int w = image.width() / reduce / kStride * kStride;
    const int h = std::min(rows, image.height() - first) / reduce / kStride * kStride;
    if (w < 4 * kStride || h < 4 * kStride || !impl_->search(image, first, reduce, w, h)) return;

    const float scale = static_cast<float>(reduce);
    const auto  toPicture = [&](Disc d) {
        d.x = d.x * scale + 0.5f * (scale - 1);
        d.y = d.y * scale + 0.5f * (scale - 1) + static_cast<float>(first);
        d.d *= scale;
        d.w *= scale;
        return d;
    };
    const Cells& spots = impl_->spots;
    spots.eachSpot(kFound, [&](float i, float j, const float* cell, float score) {
        Disc d;
        d.x = spots.place(i + cell[1]);
        d.y = spots.place(j + cell[2]);
        d.d = 16.0f * std::exp2(std::clamp(cell[3], -1.5f, 3.5f));
        d.score = score;
        found.push_back(toPicture(d));
    });
    keepBest(found, kMost);

    std::vector<Disc> towns;
    const Cells& boards = impl_->boards;
    boards.eachSpot(kBoardFound, [&](float i, float j, const float* cell, float score) {
        Disc d;
        d.x = boards.place(i + cell[1]);
        d.y = boards.place(j + cell[2]);
        d.w = 32.0f * std::exp2(std::clamp(cell[3], -1.5f, 3.5f));
        d.d = 20.0f * std::exp2(std::clamp(cell[4], -1.5f, 3.5f));
        d.score = score;
        towns.push_back(toPicture(d));
    });
    keepBest(towns, kMostBoards);
    found.insert(found.end(), towns.begin(), towns.end());
}

float SignNet::Impl::readOne(const Image& image, Disc& disc, Reading& reading) {
    reading = {};
    const auto off = [](float v) { return std::clamp(v, -kMostOff, kMostOff); };
    if (disc.board()) {
        const float s = kBoardView * disc.w / kBoardWidth;
        cutView(image, disc.x - 0.5f * kBoardWidth * s, disc.y - 0.5f * kBoardHeight * s, s, kBoardWidth, kBoardHeight, board_reader.in(0));
        if (!board_reader.run()) return 0;
        const float* kind = board_reader.out(board_reader.output("board_class"));
        const float* fit = board_reader.out(board_reader.output("board_fit"));
        reading.sign[kTownClass] = kind[0];
        reading.sign[kTownEndClass] = kind[1];
        reading.sign[kOtherClass] = kind[2];
        reading.plate[PLATE_NONE] = 1;
        const float dx = off(fit[0]), dy = off(fit[1]), wider = off(fit[2]);
        disc.x += dx * disc.w;
        disc.y += dy * disc.w;
        disc.w *= std::exp(wider);
        disc.d *= std::exp(off(fit[3]));
        return std::max({std::fabs(dx), std::fabs(dy), std::fabs(wider)});        // what the view depends on
    }
    const float s = kSignView * disc.d / kSignSize, p = kPlateView * disc.d / kPlateWidth;
    cutView(image, disc.x - 0.5f * kSignSize * s, disc.y - 0.5f * kSignSize * s, s, kSignSize, kSignSize, reader.in(reader.input("sign")));
    cutView(image, disc.x - 0.5f * kPlateWidth * p, disc.y + 0.5f * disc.d, p, kPlateWidth, kPlateHeight, reader.in(reader.input("plate")));
    if (!reader.run()) return 0;
    const float* kind = reader.out(reader.output("sign_class"));
    const float* below = reader.out(reader.output("plate_class"));
    const float* fit = reader.out(reader.output("sign_fit"));
    std::copy(kind, kind + kEndClass + 1, reading.sign.begin());
    reading.sign[kOtherClass] = kind[kRoundClasses - 1];
    std::copy(below, below + PLATE_COUNT, reading.plate.begin());
    const float dx = off(fit[0]), dy = off(fit[1]), grow = off(fit[2]);
    disc.x += dx * disc.d;
    disc.y += dy * disc.d;
    disc.d *= std::exp(grow);
    return std::max({std::fabs(dx), std::fabs(dy), std::fabs(grow)});
}

void SignNet::read(const Image& image, std::vector<Disc>& discs, std::vector<Reading>& readings) {
    readings.clear();
    if (!loaded() || discs.empty() || image.width() < 2 || image.height() < 2) return;
    readings.resize(discs.size());
    for (size_t i = 0; i < discs.size(); ++i) {
        // The finder may take the whole white board of a zone for the round sign on it. Then the first look says "something
        // else" but knows where the ring is, the second one comes close, and the third one reads it.
        const float none = discs[i].board() ? 0.95f : 0.99f;
        for (int look = 1; look <= 3; ++look) {
            const float off = impl_->readOne(image, discs[i], readings[i]);
            const auto& says = readings[i].sign;
            if (off <= kLookAgain || says[kOtherClass] >= none) break;
            if (look == 2 && (discs[i].board() || says[kEndClass] + says[kOtherClass] < 0.5f)) break;  // a limit is near enough by now
        }
        auto& kind = readings[i].sign;
        if (kind[kTownEndClass] > 0.5f && upperHalfMissing(image, discs[i])) {
            kind[kOtherClass] += kind[kTownEndClass];
            kind[kTownEndClass] = 0;
        }
    }
}

} // namespace miles
