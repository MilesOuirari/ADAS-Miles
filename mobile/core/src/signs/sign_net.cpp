#include "sign_net.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <numeric>
#include <onnxruntime_cxx_api.h>

namespace miles {
namespace {

// These numbers belong to the training: models/signs/nets.py.
constexpr int   kStride = 8;                    // picture pixels per answer of the finder
constexpr int   kSignSize = 40;
constexpr float kSignView = 1.25f;              // width of the view in sign diameters
constexpr int   kPlateWidth = 64, kPlateHeight = 48;
constexpr float kPlateView = 1.3f;

constexpr float  kFound = 0.40f;                // low, because the reader rejects what the finder takes for a sign by mistake
constexpr size_t kMost = 12;                    // signs read per picture
constexpr int    kFineWidth = 1280;             // wider pictures are reduced
constexpr float  kMostOff = 0.35f;              // largest correction, in diameters
constexpr float  kLookAgain = 0.05f;            // a sign that was further off than this is read a second time

constexpr const char* kInputs[]  = {"picture", "sign", "plate"};
constexpr const char* kOutputs[] = {"spots", "sign_class", "plate_class", "sign_fit"};

struct Tensor {
    std::vector<float>     data;
    std::array<int64_t, 4> shape{};
    void resize(int64_t n, int64_t h, int64_t w) {
        shape = {n, 3, h, w};
        data.resize(std::max<size_t>(1, static_cast<size_t>(n * 3 * h * w)));
    }
    Ort::Value value(const Ort::MemoryInfo& memory) {
        return Ort::Value::CreateTensor<float>(memory, data.data(), static_cast<size_t>(shape[0] * 3 * shape[2] * shape[3]),
                                               shape.data(), shape.size());
    }
};

} // namespace

struct SignNet::Impl {
    Ort::Env        env{ORT_LOGGING_LEVEL_ERROR, "signs"};
    Ort::Session    session{nullptr};
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Tensor          picture, sign, plate;

    /// Both networks sit in one file and share one call; what is not needed gets the smallest size.
    std::vector<Ort::Value> run() {
        const Ort::Value in[] = {picture.value(memory), sign.value(memory), plate.value(memory)};
        return session.Run(Ort::RunOptions{nullptr}, kInputs, in, std::size(kInputs), kOutputs, std::size(kOutputs));
    }

    /// Reads the signs with the given numbers, corrects their discs and gives how far these were off.
    std::vector<float> readSome(const Image& image, const std::vector<size_t>& which, std::vector<Disc>& discs, std::vector<Reading>& readings);

    bool fits() {
        if (session.GetInputCount() != std::size(kInputs) || session.GetOutputCount() != std::size(kOutputs)) return false;
        Ort::AllocatorWithDefaultOptions a;
        for (size_t i = 0; i < std::size(kInputs); ++i)
            if (session.GetInputNameAllocated(i, a).get() != std::string(kInputs[i])) return false;
        for (size_t i = 0; i < std::size(kOutputs); ++i)
            if (session.GetOutputNameAllocated(i, a).get() != std::string(kOutputs[i])) return false;
        picture.resize(1, 4 * kStride, 4 * kStride);
        sign.resize(1, kSignSize, kSignSize);
        plate.resize(1, kPlateHeight, kPlateWidth);
        const auto out = run();
        return out[0].GetTensorTypeAndShapeInfo().GetShape() == std::vector<int64_t>{1, 4, 4, 4} &&
               out[1].GetTensorTypeAndShapeInfo().GetShape() == std::vector<int64_t>{1, kSignClasses} &&
               out[2].GetTensorTypeAndShapeInfo().GetShape() == std::vector<int64_t>{1, PLATE_COUNT} &&
               out[3].GetTensorTypeAndShapeInfo().GetShape() == std::vector<int64_t>{1, 3};
    }
};

SignNet::SignNet() : impl_(std::make_unique<Impl>()) {}
SignNet::~SignNet() = default;

bool SignNet::loaded() const { return static_cast<bool>(impl_->session); }

bool SignNet::load(const std::string& path, int threads) {
    try {
        Ort::SessionOptions o;
        o.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        o.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        o.SetInterOpNumThreads(1);
        o.SetIntraOpNumThreads(std::clamp(threads, 1, 4));
        o.AddConfigEntry("session.intra_op.allow_spinning", "0");    // waiting threads must sleep: battery
        impl_->session = Ort::Session(impl_->env, path.c_str(), o);
        if (impl_->fits()) return true;
        logError("signs: not a sign model");
    } catch (const std::exception& e) {
        logError("signs: cannot load the model (%s)", e.what());
    }
    impl_->session = Ort::Session{nullptr};
    return false;
}

void SignNet::find(const Image& image, int first_row, int rows, std::vector<Disc>& found) {
    found.clear();
    if (!loaded()) return;
    const int reduce = std::max(1, (image.width() + kFineWidth / 4) / kFineWidth);
    const int first = std::clamp(first_row, 0, image.height());
    const int w = image.width() / reduce / kStride * kStride;
    const int h = std::min(rows, image.height() - first) / reduce / kStride * kStride;
    if (w < 4 * kStride || h < 4 * kStride) return;

    Impl& m = *impl_;
    m.picture.resize(1, h, w);
    copyRows(image, first, reduce, w, h, m.picture.data.data());
    m.sign.resize(0, kSignSize, kSignSize);
    m.plate.resize(0, kPlateHeight, kPlateWidth);
    const auto   out = m.run();
    const float* spot = out[0].GetTensorData<float>();
    const int    cols = w / kStride, lines = h / kStride, cells = cols * lines;
    const float  limit = std::log(kFound / (1 - kFound)), scale = static_cast<float>(reduce);
    for (int j = 0; j < lines; ++j) {
        for (int i = 0; i < cols; ++i) {
            const int   at = j * cols + i;
            const float s = spot[at];
            if (!(s > limit)) continue;
            bool top = true;
            for (int y = std::max(0, j - 1); y <= std::min(lines - 1, j + 1) && top; ++y)
                for (int x = std::max(0, i - 1); x <= std::min(cols - 1, i + 1); ++x) top = top && spot[y * cols + x] <= s;
            if (!top) continue;
            Disc d;
            d.x = (static_cast<float>(i) + spot[cells + at]) * kStride + 0.5f * (kStride - 1);
            d.y = (static_cast<float>(j) + spot[2 * cells + at]) * kStride + 0.5f * (kStride - 1);
            d.d = 16.0f * std::exp2(std::clamp(spot[3 * cells + at], -1.5f, 3.5f)) * scale;
            d.x = d.x * scale + 0.5f * (scale - 1);
            d.y = d.y * scale + 0.5f * (scale - 1) + static_cast<float>(first);
            d.score = 1 / (1 + std::exp(-s));
            found.push_back(d);
        }
    }
    std::sort(found.begin(), found.end(), [](const Disc& a, const Disc& b) { return a.score > b.score; });
    size_t kept = 0;
    for (const Disc& d : found) {                // large signs can cause two spots
        const bool same = std::any_of(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(kept), [&](const Disc& k) {
            return std::hypot(k.x - d.x, k.y - d.y) < 0.5f * std::max(k.d, d.d);
        });
        if (!same) found[kept++] = d;
        if (kept == kMost) break;
    }
    found.resize(kept);
}

std::vector<float> SignNet::Impl::readSome(const Image& image, const std::vector<size_t>& which, std::vector<Disc>& discs,
                                          std::vector<Reading>& readings) {
    const auto n = static_cast<int64_t>(which.size());
    picture.resize(1, 4 * kStride, 4 * kStride);
    sign.resize(n, kSignSize, kSignSize);
    plate.resize(n, kPlateHeight, kPlateWidth);
    for (size_t i = 0; i < which.size(); ++i) {
        const Disc& d = discs[which[i]];
        const float s = kSignView * d.d / kSignSize, p = kPlateView * d.d / kPlateWidth;
        cutView(image, d.x - 0.5f * kSignSize * s, d.y - 0.5f * kSignSize * s, s, kSignSize, kSignSize,
                sign.data.data() + i * 3 * kSignSize * kSignSize);
        cutView(image, d.x - 0.5f * kPlateWidth * p, d.y + 0.5f * d.d, p, kPlateWidth, kPlateHeight,
                plate.data.data() + i * 3 * kPlateHeight * kPlateWidth);
    }
    const auto   out = run();
    const float* s = out[1].GetTensorData<float>();
    const float* p = out[2].GetTensorData<float>();
    const float* f = out[3].GetTensorData<float>();
    std::vector<float> off;
    for (size_t i : which) {
        std::copy(s, s + kSignClasses, readings[i].sign.begin());
        std::copy(p, p + PLATE_COUNT, readings[i].plate.begin());
        const float dx = std::clamp(f[0], -kMostOff, kMostOff), dy = std::clamp(f[1], -kMostOff, kMostOff);
        const float grow = std::clamp(f[2], -kMostOff, kMostOff);
        Disc& d = discs[i];
        d.x += dx * d.d;
        d.y += dy * d.d;
        d.d *= std::exp(grow);
        off.push_back(std::max({std::fabs(dx), std::fabs(dy), std::fabs(grow)}));
        s += kSignClasses;
        p += PLATE_COUNT;
        f += 3;
    }
    return off;
}

void SignNet::read(const Image& image, std::vector<Disc>& discs, std::vector<Reading>& readings) {
    readings.clear();
    if (!loaded() || discs.empty() || image.width() < 2 || image.height() < 2) return;
    readings.resize(discs.size());
    std::vector<size_t> all(discs.size()), again;
    std::iota(all.begin(), all.end(), size_t{0});
    const std::vector<float> off = impl_->readSome(image, all, discs, readings);
    for (size_t i : all) if (off[i] > kLookAgain && readings[i].sign[kOtherClass] < 0.95f) again.push_back(i);
    if (!again.empty()) impl_->readSome(image, again, discs, readings);
}

} // namespace miles
