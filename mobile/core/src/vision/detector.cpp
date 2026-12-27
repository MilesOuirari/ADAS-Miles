#include "miles/detector.hpp"
#include "miles/log.hpp"
#include "miles/road.hpp"
#include "letterbox.hpp"
#include "yolox.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <onnxruntime_cxx_api.h>

namespace miles {
namespace {

constexpr int64_t kLargestSide = 2048;

} // namespace

struct Detector::Impl {
    Ort::Env     env{ORT_LOGGING_LEVEL_ERROR, "detector"};
    Ort::Session session{nullptr};
    std::string  input_name, output_name;
    int width = 0, height = 0;             // of the network input
    std::vector<float> input, output;
    Ort::Value input_value{nullptr}, output_value{nullptr};
    Letterbox letterbox;
    std::vector<Detection> crop;

    Ort::Session open(const std::string& path, int threads, bool xnnpack) {
        Ort::SessionOptions o;
        o.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        o.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        o.SetInterOpNumThreads(1);
        // Waiting threads must sleep: spinning costs battery and heats the phone.
        o.AddConfigEntry("session.intra_op.allow_spinning", "0");
        o.AddConfigEntry("session.inter_op.allow_spinning", "0");
        if (xnnpack) {                     // brings its own threads
            o.AppendExecutionProvider("XNNPACK", {{"intra_op_num_threads", std::to_string(threads)}});
            o.SetIntraOpNumThreads(1);
        } else {
            o.SetIntraOpNumThreads(threads);
        }
        return Ort::Session(env, path.c_str(), o);
    }

    /// Reads names and sizes. The model must be a YOLOX with fixed input size.
    bool describe(Ort::Session& s) {
        if (s.GetInputCount() != 1 || s.GetOutputCount() != 1) return false;
        Ort::AllocatorWithDefaultOptions memory;
        input_name = s.GetInputNameAllocated(0, memory).get();
        output_name = s.GetOutputNameAllocated(0, memory).get();
        const auto in_type = s.GetInputTypeInfo(0), out_type = s.GetOutputTypeInfo(0);
        const auto in = in_type.GetTensorTypeAndShapeInfo(), out = out_type.GetTensorTypeAndShapeInfo();
        if (in.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
            out.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) return false;
        std::vector<int64_t> i = in.GetShape(), o = out.GetShape();
        if (i.size() != 4 || i[0] != 1 || i[1] != 3) return false;
        for (size_t k : {size_t{2}, size_t{3}}) if (i[k] < 32 || i[k] > kLargestSide || i[k] % 32) return false;
        height = static_cast<int>(i[2]);
        width = static_cast<int>(i[3]);
        if (o != std::vector<int64_t>{1, yolox::cells(width, height), yolox::kValues}) return false;

        // Some structure, so that comparing two ways of running the network means something.
        input.resize(static_cast<size_t>(3 * width * height));
        for (size_t k = 0; k < input.size(); ++k) input[k] = static_cast<float>(k / 16 * 37 % 256);
        output.assign(static_cast<size_t>(o[1] * o[2]), 0.0f);
        const auto cpu = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        input_value = Ort::Value::CreateTensor<float>(cpu, input.data(), input.size(), i.data(), i.size());
        output_value = Ort::Value::CreateTensor<float>(cpu, output.data(), output.size(), o.data(), o.size());
        return true;
    }

    void infer(Ort::Session& s) {
        const char* in[] = {input_name.c_str()};
        const char* out[] = {output_name.c_str()};
        s.Run(Ort::RunOptions{nullptr}, in, &input_value, 1, out, &output_value, 1);
    }

    /// Best time of a few passes over what is in `input` [ms].
    double measure(Ort::Session& s) {
        double best = 1e9;
        for (int i = 0; i < 4; ++i) {
            const auto a = std::chrono::steady_clock::now();
            infer(s);
            const std::chrono::duration<double, std::milli> d = std::chrono::steady_clock::now() - a;
            if (i > 0) best = std::min(best, d.count());       // the first pass allocates
        }
        return best;
    }

    /// Some phones run the network faster with XNNPACK, others do not: try it once
    /// and use it only if it is clearly faster and gives the same numbers.
    void tryXnnpack(const std::string& path, int threads) {
        const std::vector<std::string> packed = Ort::GetAvailableProviders();
        if (std::find(packed.begin(), packed.end(), "XnnpackExecutionProvider") == packed.end()) return;
        try {
            const double plain = measure(session);
            const std::vector<float> expected = output;
            Ort::Session other = open(path, threads, true);
            const double fast = measure(other);
            float error = 0;
            for (size_t i = 0; i < output.size(); ++i) error = std::max(error, std::fabs(output[i] - expected[i]));
            const bool better = fast < 0.9 * plain && error < 0.02f;
            logInfo("detector: %.0f ms, with XNNPACK %.0f ms, difference %.4f", plain, fast, static_cast<double>(error));
            if (better) session = std::move(other);
        } catch (const std::exception& e) {
            logInfo("detector: XNNPACK not used (%s)", e.what());
        }
    }

    /// Returns picture pixels per network pixel.
    float look(const Image& image, const Part& part, bool enlarged, float gamma, std::vector<Detection>& found) {
        yolox::Look l;
        l.part = part;
        l.crop = enlarged;
        l.step = letterbox.fill(image, part, width, height, gamma, input.data());
        found.clear();
        if (l.step <= 0) return 0;
        infer(session);
        yolox::decode(output.data(), width, height, l, found);
        yolox::suppress(found);
        return l.step;
    }
};

Detector::Detector() : impl_(std::make_unique<Impl>()) {}
Detector::~Detector() = default;

bool Detector::load(const std::string& path, int threads) {
    threads = std::clamp(threads, 1, 8);
    try {
        impl_->session = impl_->open(path, threads, false);
        if (!impl_->describe(impl_->session)) {
            impl_->session = Ort::Session{nullptr};
            logError("detector: not a YOLOX model with COCO classes and a fixed input size");
            return false;
        }
        impl_->tryXnnpack(path, threads);
        return true;
    } catch (const std::exception& e) {
        impl_->session = Ort::Session{nullptr};
        logError("detector: cannot load the model (%s)", e.what());
        return false;
    }
}

bool Detector::loaded() const { return static_cast<bool>(impl_->session); }

std::vector<Detection> Detector::run(const Image& image, const Box& road_crop) {
    std::vector<Detection> found;
    const int w = image.width(), h = image.height();
    if (!loaded() || w < 32 || h < 32) return found;
    const bool twice = road_crop.width() > 0 && road_crop.height() > 0;
    try {
        const float horizon = twice ? (road_crop.y0 + road_crop.y1) / 2 : static_cast<float>(h) / 2;
        const Part whole = yolox::wholeView(w, h, impl_->width, impl_->height, horizon);
        const float gamma = nightGamma(brightness(image, whole));
        impl_->look(image, whole, false, gamma, found);
        if (twice) {
            const Part part = yolox::enlargedView(road_crop, w, h, impl_->width, impl_->height);
            const float step = impl_->look(image, part, true, gamma, impl_->crop);
            yolox::merge(found, impl_->crop, part, step, w, h);
        }
        yolox::finish(found, whole, w, h);
    } catch (const std::exception& e) {
        logError("detector: %s", e.what());
        found.clear();
    }
    return found;
}

Box Detector::roadCrop(const Intrinsics& cam, const CameraPose& pose, float curvature) {
    // 60 m ahead matters most: near cars are large enough in the whole picture.
    constexpr float kAhead = 60.0f;
    const RoadView view{cam, pose, 0.0f};
    const float w = static_cast<float>(cam.width), h = static_cast<float>(cam.height);
    const float side = 0.5f * std::clamp(curvature, -0.01f, 0.01f) * kAhead * kAhead;
    float u = cam.cx, v = cam.cy;
    if (w < 1 || h < 1 || cam.fx <= 0 || !view.toPixel(kAhead, side, pose.height, u, v)) return {};
    // 26 by 15 degrees: neighbouring lanes from 25 m on, and lorries up to their roof.
    const float half_w = 0.23f * cam.fx, up = 0.13f * cam.fy, down = 0.13f * cam.fy;
    const Box b{std::clamp(u - half_w, 0.0f, w), std::clamp(v - up, 0.0f, h),
                std::clamp(u + half_w, 0.0f, w), std::clamp(v + down, 0.0f, h)};
    return b.width() >= 32 && b.height() >= 32 ? b : Box{};
}

} // namespace miles
