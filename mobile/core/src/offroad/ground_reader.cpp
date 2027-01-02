/// @file ground_reader.cpp  From a picture to relative depth and kind of ground: runs the ground network (models/ground).
#include "miles/terrain.hpp"
#include "miles/log.hpp"
#include "miles/net.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr int kKinds = static_cast<int>(GroundKind::COUNT);
constexpr float kBelowHorizon = 0.2f;              ///< The middle of the part lies so far below the horizon, in its own heights

/// Which input samples make up every output sample: the mean over what it covers, as the training pictures were made small.
/// Never less than one sample wide, which is plain interpolation when enlarging.
struct Weights {
    std::vector<int>   begin, count;
    std::vector<float> weight;
    int most = 0;

    /// `from`: edge of the part, counted from the outer edge of the first sample.
    void build(float from, float size, int in, int out) {
        const float step = size / static_cast<float>(out), half = std::max(1.0f, step) / 2;
        most = static_cast<int>(std::ceil(2 * half)) + 2;
        begin.assign(static_cast<size_t>(out), 0);
        count.assign(static_cast<size_t>(out), 0);
        weight.assign(static_cast<size_t>(out) * static_cast<size_t>(most), 0.0f);
        for (int i = 0; i < out; ++i) {
            const float middle = std::clamp(from + (static_cast<float>(i) + 0.5f) * step, 0.5f, static_cast<float>(in) - 0.5f);
            const int first = std::max(0, static_cast<int>(std::floor(middle - half)));
            float* w = &weight[static_cast<size_t>(i) * static_cast<size_t>(most)];
            float sum = 0;
            int n = 0;
            for (int k = first; k < in && n < most; ++k) {
                const float part = std::min(middle + half, static_cast<float>(k) + 1) - std::max(middle - half, static_cast<float>(k));
                if (part <= 0 && n > 0) break;
                w[n++] = std::max(part, 0.0f);
                sum += std::max(part, 0.0f);
            }
            for (int k = 0; k < n; ++k) w[k] /= sum;
            begin[static_cast<size_t>(i)] = first;
            count[static_cast<size_t>(i)] = n;
        }
    }
};

} // namespace

struct GroundReader::Impl {
    Net     net;
    bool    ready = false;
    Weights across, down;
    std::vector<float> row;                        ///< One output row at full input width

    /// One input with three colours and at least one of the two answers, each in its known form.
    bool fits() const {
        if (net.inputs().size() != 1 || net.inputs()[0].channels != 3 || net.inputs()[0].rows < 8 || net.inputs()[0].columns < 8) return false;
        const int depth = net.output("depth"), ground = net.output("ground");
        if (depth < 0 && ground < 0) return false;
        const auto channels = [&](int i) { return net.outputs()[static_cast<size_t>(i)].channels; };
        return (depth < 0 || channels(depth) == 1) && (ground < 0 || channels(ground) == kKinds);
    }

    void fill(const Image& image, const Box& area) {
        const NetMap& in = net.inputs()[0];
        across.build(area.x0 + 0.5f, area.width(), image.width(), in.columns);
        down.build(area.y0 + 0.5f, area.height(), image.height(), in.rows);
        const size_t samples = static_cast<size_t>(image.width()) * 3;
        // Only the columns that are needed.
        const size_t from = static_cast<size_t>(across.begin.front()) * 3;
        const size_t to = static_cast<size_t>(across.begin.back() + across.count.back()) * 3;
        row.resize(samples);
        float* out = net.in(0);
        for (int y = 0; y < in.rows; ++y) {
            std::fill(row.begin() + static_cast<long>(from), row.begin() + static_cast<long>(to), 0.0f);
            for (int k = 0; k < down.count[static_cast<size_t>(y)]; ++k) {
                const float w = down.weight[static_cast<size_t>(y) * static_cast<size_t>(down.most) + static_cast<size_t>(k)] / 255;
                const uint8_t* line = image.rgb.data() + static_cast<size_t>(down.begin[static_cast<size_t>(y)] + k) * samples;
                for (size_t i = from; i < to; ++i) row[i] += w * static_cast<float>(line[i]);
            }
            for (int x = 0; x < in.columns; ++x, out += 3) {
                const float* w = &across.weight[static_cast<size_t>(x) * static_cast<size_t>(across.most)];
                const float* p = &row[static_cast<size_t>(across.begin[static_cast<size_t>(x)]) * 3];
                float r = 0, g = 0, b = 0;
                for (int k = 0; k < across.count[static_cast<size_t>(x)]; ++k, p += 3) { r += w[k] * p[0]; g += w[k] * p[1]; b += w[k] * p[2]; }
                out[0] = r; out[1] = g; out[2] = b;
            }
        }
    }

    void readKinds(const float* score, GroundLook& out) const {
        const size_t cells = static_cast<size_t>(out.kind_columns) * static_cast<size_t>(out.kind_rows);
        out.kind.assign(cells, static_cast<uint8_t>(GroundKind::UNKNOWN));
        out.sure.assign(cells, 0);
        for (size_t i = 0; i < cells; ++i, score += kKinds) {
            int best = 0;
            for (int k = 1; k < kKinds; ++k) if (score[k] > score[best]) best = k;
            float sum = 0;
            for (int k = 0; k < kKinds; ++k) sum += std::exp(score[k] - score[best]);
            if (!std::isfinite(sum) || sum < 1) continue;                  // damaged numbers: not known
            out.kind[i] = static_cast<uint8_t>(best);
            out.sure[i] = static_cast<uint8_t>(std::lround(255.0f / sum));
        }
    }
};

GroundReader::GroundReader() : impl_(std::make_unique<Impl>()) {}
GroundReader::~GroundReader() = default;

bool GroundReader::load(const std::string& model_path, int threads) {
    impl_->ready = impl_->net.open(model_path, threads);
    if (impl_->ready && !impl_->fits()) {
        logError("ground: not a network for the ground without roads");
        impl_->ready = false;
    }
    return impl_->ready;
}

bool GroundReader::loaded() const { return impl_->ready; }
float GroundReader::milliseconds() const { return impl_->ready ? impl_->net.milliseconds() : 0; }

Box GroundReader::area(const Intrinsics& cam, float horizon) const {
    const float w = static_cast<float>(cam.width), h = static_cast<float>(cam.height);
    if (!impl_->ready || w < 2 || h < 2) return {};
    const NetMap& in = impl_->net.inputs()[0];
    const float shape = static_cast<float>(in.columns) / static_cast<float>(in.rows);
    // Edges of the picture lie half a pixel before the middle of its first pixel.
    const float high = w / shape;
    if (high >= h) {                               // a low, wide picture: all of its height, and a little is lost at both sides
        const float wide = h * shape, left = (w - wide) / 2 - 0.5f;
        return {left, -0.5f, left + wide, h - 0.5f};
    }
    if (!std::isfinite(horizon)) horizon = h / 2;
    const float top = std::clamp(horizon + (kBelowHorizon - 0.5f) * high, -0.5f, h - 0.5f - high);
    return {-0.5f, top, w - 0.5f, top + high};
}

bool GroundReader::run(const Image& image, const Box& area, GroundLook& out) {
    out = {};
    const int w = image.width(), h = image.height();
    if (!loaded() || w < 2 || h < 2 || image.rgb.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 3) return false;
    // What lies outside of the picture is filled with its edge, but most of the part has to be inside.
    if (!(area.width() >= 2 && area.height() >= 2 && area.x0 > -0.5f * static_cast<float>(w) && area.x1 < 1.5f * static_cast<float>(w) &&
          area.y0 > -0.5f * static_cast<float>(h) && area.y1 < 1.5f * static_cast<float>(h))) return false;
    Net& net = impl_->net;
    impl_->fill(image, area);
    if (!net.run()) return false;
    out.t = image.t;
    out.area = area;
    if (const int i = net.output("depth"); i >= 0) {
        const NetMap& m = net.outputs()[static_cast<size_t>(i)];
        out.depth_columns = m.columns;
        out.depth_rows = m.rows;
        out.depth.assign(net.out(i), net.out(i) + m.size());
    }
    if (const int i = net.output("ground"); i >= 0) {
        const NetMap& m = net.outputs()[static_cast<size_t>(i)];
        out.kind_columns = m.columns;
        out.kind_rows = m.rows;
        impl_->readKinds(net.out(i), out);
    }
    return true;
}

} // namespace miles
