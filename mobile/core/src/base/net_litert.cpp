/// @file net_litert.cpp  Networks with LiteRT: XNNPACK on the CPU, OpenCL on the GPU, the library of the maker on the NPU.
#include "net_runner.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>
#include <litert/c/litert_compiled_model.h>
#include <litert/c/litert_environment.h>
#include <litert/c/litert_model.h>
#include <litert/c/litert_opaque_options.h>
#include <litert/c/litert_options.h>
#include <litert/c/litert_tensor_buffer.h>
#include <litert/c/litert_tensor_buffer_requirements.h>
#if defined(__aarch64__)
#include <sys/auxv.h>
#endif

namespace miles {
namespace {

// Values of the option texts below, from the headers of LiteRT 2.5 (litert/c/options).
constexpr int kWarnings = 2;
constexpr int kGpuPrecision16 = 1, kGpuPriorityLow = 1;
constexpr int kHtpSustained = 1, kHtpPriorityLow = 1;              // the display and the camera come first
constexpr int kXnnpackBytes = 0x1 | 0x2, kXnnpackHalf = 0x4;       // 8-bit kernels; float files with 16 bits

/// Throws a readable reason. Caught in openLiteRt() and run(): nothing leaves this file.
struct Problem { std::string text; };

void check(LiteRtStatus status, const char* step) {
    if (status == kLiteRtStatusOk) return;
    // Only the library for Android knows the names.
    const auto name = reinterpret_cast<decltype(&LiteRtGetStatusString)>(loadedFunction("libLiteRt.so", "LiteRtGetStatusString"));
    throw Problem{std::string(step) + ": error " + std::to_string(status) + (name ? std::string(" ") + name(status) : "")};
}

LiteRtHwAcceleratorSet hardware(Chip chip) {
    return chip == Chip::NPU ? kLiteRtHwAcceleratorNpu : chip == Chip::GPU ? kLiteRtHwAcceleratorGpu : kLiteRtHwAcceleratorCpu;
}

/// One per chip for the whole process: the drivers of GPU and NPU do not like to be started twice.
LiteRtEnvironment environment(Chip chip, const NetHost& host) {
    static struct Place {
        std::mutex lock;                       // one for each: a driver that hangs must not hold up the CPU
        LiteRtEnvironment made = nullptr;
        std::string libraries, cache, npu;     // the environment keeps the pointers
    } places[3];
    Place& place = places[static_cast<size_t>(chip)];
    const std::lock_guard<std::mutex> hold(place.lock);
    LiteRtEnvironment& e = place.made;
    if (e) return e;

    std::string &libraries = place.libraries, &cache = place.cache, &npu = place.npu;
    libraries = host.library_dir;
    cache = cacheFolder(host, chip);
    if (chip == Chip::NPU) {
        const std::string maker = npuMaker(chipNames());
        if (maker.empty()) throw Problem{"no NPU that the app knows"};
        npu = npuFolder(host, maker);
        if (npu.empty() || !makeFolder(cache)) throw Problem{"the state folder cannot be written"};
    }
    std::vector<LiteRtEnvOption> options;
    const auto add = [&](LiteRtEnvOptionTag tag, LiteRtAny value) { options.push_back({tag, value}); };
    const auto text = [](const std::string& s) { LiteRtAny a; a.type = kLiteRtAnyTypeString; a.str_value = s.c_str(); return a; };
    const auto number = [](int64_t n) { LiteRtAny a; a.type = kLiteRtAnyTypeInt; a.int_value = n; return a; };
    add(kLiteRtEnvOptionTagMinLoggerSeverity, number(kWarnings));
    add(kLiteRtEnvOptionTagAutoRegisterAccelerators, number(hardware(chip) | kLiteRtHwAcceleratorCpu));
    if (chip != Chip::CPU) add(kLiteRtEnvOptionTagRuntimeLibraryDir, text(libraries));
    if (chip == Chip::NPU) {
        add(kLiteRtEnvOptionTagCompilerPluginLibraryDir, text(npu));
        add(kLiteRtEnvOptionTagDispatchLibraryDir, text(npu));
        add(kLiteRtEnvOptionTagCompilerCacheDir, text(cache));
    }
    check(LiteRtCreateEnvironment(static_cast<int>(options.size()), options.data(), &e), "start");
    return e;
}

/// Options travel as a small text in TOML.
void addOptions(LiteRtOptions options, const char* who, const std::string& text) {
    LiteRtOpaqueOptions o = nullptr;
    char* copy = strdup(text.c_str());
    if (LiteRtCreateOpaqueOptions(who, copy, [](void* p) { free(p); }, &o) != kLiteRtStatusOk) { free(copy); return; }
    LiteRtAddOpaqueOptions(options, o);
}

bool halfFloatCpu() {
#if defined(__aarch64__)
    constexpr unsigned long kHalfScalar = 1ul << 9, kHalfVector = 1ul << 10;     // HWCAP_FPHP, HWCAP_ASIMDHP
    const unsigned long can = getauxval(AT_HWCAP);
    return (can & kHalfScalar) && (can & kHalfVector);
#else
    return false;
#endif
}

NetMap describe(const char* name, const LiteRtRankedTensorType& type) {
    NetMap m;
    m.name = name ? name : "";
    const LiteRtLayout& l = type.layout;
    const int rank = static_cast<int>(l.rank);
    // [1, rows, columns, channels]; fewer axes: the missing ones count 1. The first axis is always one picture.
    int d[4] = {1, 1, 1, 1};
    if (rank < 1 || rank > 4) throw Problem{"a map has " + std::to_string(rank) + " axes"};
    if (rank == 4) std::copy(l.dimensions, l.dimensions + 4, d);
    else if (rank == 3) { d[0] = l.dimensions[0]; d[1] = l.dimensions[1]; d[3] = l.dimensions[2]; }
    else if (rank == 2) { d[0] = l.dimensions[0]; d[3] = l.dimensions[1]; }
    else d[3] = l.dimensions[0];
    constexpr int kLargest = 1 << 16;
    if (d[0] != 1) throw Problem{"works on several pictures at once"};
    for (int k : {d[1], d[2], d[3]}) if (k < 1 || k > kLargest) throw Problem{"no fixed size"};
    m.rows = d[1]; m.columns = d[2]; m.channels = d[3];
    if (m.size() > (size_t{1} << 26)) throw Problem{"map too large"};
    return m;
}

/// A tensor that lives in memory of the chip.
struct Port {
    LiteRtTensorBuffer buffer = nullptr;
    LiteRtElementType  type = kLiteRtElementTypeFloat32;
    float   scale = 0;
    int     zero = 0;
    size_t  count = 0;

    ~Port() { if (buffer) LiteRtDestroyTensorBuffer(buffer); }

    void write(const std::vector<float>& from) {
        void* to = nullptr;
        check(LiteRtLockTensorBuffer(buffer, &to, kLiteRtTensorBufferLockModeWrite), "input");
        if (type == kLiteRtElementTypeFloat32) {
            std::memcpy(to, from.data(), count * sizeof(float));
        } else {
            auto* b = static_cast<int8_t*>(to);
            const float k = 1.0f / scale, z = static_cast<float>(zero) + 128.5f;      // rounds, without a call per number
            for (size_t i = 0; i < count; ++i)
                b[i] = static_cast<int8_t>(static_cast<int>(std::clamp(from[i] * k + z, 0.0f, 255.0f)) - 128);
        }
        check(LiteRtUnlockTensorBuffer(buffer), "input");
    }

    void read(std::vector<float>& to) {
        void* from = nullptr;
        check(LiteRtLockTensorBuffer(buffer, &from, kLiteRtTensorBufferLockModeRead), "output");
        if (type == kLiteRtElementTypeFloat32) {
            std::memcpy(to.data(), from, count * sizeof(float));
        } else {
            const auto* b = static_cast<const int8_t*>(from);
            for (size_t i = 0; i < count; ++i) to[i] = scale * static_cast<float>(b[i] - zero);
        }
        check(LiteRtUnlockTensorBuffer(buffer), "output");
    }
};

class LiteRtRunner final : public Runner {
public:
    /// `file` is one of the files of the network `path`.
    LiteRtRunner(const std::string& path, const std::string& file, Way way, int threads, const NetHost& host) {
        struct stat info {};
        if (stat(file.c_str(), &info) != 0 || info.st_size < 64) throw Problem{"no such file"};
        const LiteRtEnvironment env = environment(way.chip, host);
        LiteRtModel model = nullptr;
        check(LiteRtCreateModelFromFile(env, file.c_str(), &model), "read the file");
        model_.reset(model);

        LiteRtOptions options = nullptr;
        check(LiteRtCreateOptions(&options), "options");
        const std::unique_ptr<LiteRtOptionsT, void (*)(LiteRtOptions)> hold(options, LiteRtDestroyOptions);
        LiteRtCompiledModel compiled = nullptr;
        // Parts that only the CPU can do would cost more than the fast chip gives, so NPU and GPU get no helper.
        check(LiteRtSetOptionsHardwareAccelerators(options, hardware(way.chip)), "options");
        describeWork(options, file, info, way, threads, host, path);
        check(LiteRtCreateCompiledModel(env, model, options, &compiled), "prepare");
        compiled_.reset(compiled);
        bool complete = way.chip == Chip::CPU;
        if (!complete && (LiteRtCompiledModelIsNonCpuFullyAccelerated(compiled, &complete) != kLiteRtStatusOk || !complete))
            throw Problem{"runs only in part on this chip"};
        connect(env);
    }

    bool run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out) override {
        try {
            for (size_t i = 0; i < in_.size(); ++i) in_[i]->write(in[i]);
            check(LiteRtRunCompiledModel(compiled_.get(), 0, in_list_.size(), in_list_.data(), out_list_.size(), out_list_.data()), "run");
            for (size_t i = 0; i < out_.size(); ++i) out_[i]->read(out[i]);
            return true;
        } catch (const Problem& p) {
            logError("net: %s", p.text.c_str());
            return false;
        }
    }

private:
    static void describeWork(LiteRtOptions options, const std::string& file, const struct stat& info, Way way, int threads,
                             const NetHost& host, const std::string& path) {
        if (way.chip == Chip::CPU) {
            const int kernels = kXnnpackBytes | (!way.bytes && halfFloatCpu() ? kXnnpackHalf : 0);
            addOptions(options, "xnnpack", "num_threads = " + std::to_string(threads) + "\nflags = " + std::to_string(kernels) + "\n");
        } else if (way.chip == Chip::GPU) {
            std::string t = "precision = " + std::to_string(kGpuPrecision16) + "\npriority = " + std::to_string(kGpuPriorityLow) +
                            "\nhint_fully_delegated_to_single_delegate = true\n";
            const std::string store = cacheFolder(host, way, path);
            if (!host.state_dir.empty() && makeFolder(store)) {     // compiled programs: the second start takes a fraction of the first one
                const size_t slash = file.find_last_of('/');
                t += "serialization_dir = \"" + store + "\"\nserialize_program_cache = true\nmodel_cache_key = \"" +
                     file.substr(slash == std::string::npos ? 0 : slash + 1) + "-" + std::to_string(info.st_size) + "\"\n";
            }
            addOptions(options, "gpu_options", t);
        } else {
            // The part that runs on the NPU itself is looked for in this folder only.
            addOptions(options, "qualcomm", "qnn_lib_dir = \"" + host.library_dir + "\"\nhtp_performance_mode = " +
                                            std::to_string(kHtpSustained) + "\ngraph_priority = " + std::to_string(kHtpPriorityLow) + "\n");
            addOptions(options, "mediatek", "performance_mode = 2\n");                      // sustained speed
            addOptions(options, "compiler_options_string", "reject_partial_compilation = true\n");
        }
    }

    void connect(LiteRtEnvironment env) {
        LiteRtSignature signature = nullptr;
        check(LiteRtGetModelSignature(model_.get(), 0, &signature), "signature");
        LiteRtParamIndex ins = 0, outs = 0;
        check(LiteRtGetNumSignatureInputs(signature, &ins), "inputs");
        check(LiteRtGetNumSignatureOutputs(signature, &outs), "outputs");
        if (ins < 1 || outs < 1 || ins > 16 || outs > 64) throw Problem{"unusual number of inputs or outputs"};
        for (LiteRtParamIndex i = 0; i < ins; ++i) {
            const char* name = nullptr;
            LiteRtTensor tensor = nullptr;
            LiteRtTensorBufferRequirements needs = nullptr;
            check(LiteRtGetSignatureInputName(signature, i, &name), "inputs");
            check(LiteRtGetSignatureInputTensorByIndex(signature, i, &tensor), "inputs");
            check(LiteRtGetCompiledModelInputBufferRequirements(compiled_.get(), 0, i, &needs), "inputs");
            in_.push_back(port(env, name, tensor, needs, inputs));
            in_list_.push_back(in_.back()->buffer);
        }
        for (LiteRtParamIndex i = 0; i < outs; ++i) {
            const char* name = nullptr;
            LiteRtTensor tensor = nullptr;
            LiteRtTensorBufferRequirements needs = nullptr;
            check(LiteRtGetSignatureOutputName(signature, i, &name), "outputs");
            check(LiteRtGetSignatureOutputTensorByIndex(signature, i, &tensor), "outputs");
            check(LiteRtGetCompiledModelOutputBufferRequirements(compiled_.get(), 0, i, &needs), "outputs");
            out_.push_back(port(env, name, tensor, needs, outputs));
            out_list_.push_back(out_.back()->buffer);
            steps.push_back(out_.back()->type == kLiteRtElementTypeInt8 ? out_.back()->scale : 0.0f);
        }
    }

    static std::unique_ptr<Port> port(LiteRtEnvironment env, const char* name, LiteRtTensor tensor, LiteRtTensorBufferRequirements needs,
                                      std::vector<NetMap>& maps) {
        LiteRtRankedTensorType type {};
        check(LiteRtGetRankedTensorType(tensor, &type), "sizes");
        maps.push_back(describe(name, type));
        auto p = std::make_unique<Port>();
        p->type = type.element_type;
        p->count = maps.back().size();
        if (p->type == kLiteRtElementTypeInt8) {
            LiteRtQuantizationPerTensor q {};
            check(LiteRtGetPerTensorQuantization(tensor, &q), "scale");
            p->scale = q.scale;
            p->zero = static_cast<int>(q.zero_point);
            if (!(p->scale > 0)) throw Problem{"map without a scale"};
        } else if (p->type != kLiteRtElementTypeFloat32) {
            throw Problem{"numbers of an unknown type"};
        }
        check(LiteRtCreateManagedTensorBufferFromRequirements(env, &type, needs, &p->buffer), "memory");
        return p;
    }

    struct Close {
        void operator()(LiteRtModel m) const { LiteRtDestroyModel(m); }
        void operator()(LiteRtCompiledModel m) const { LiteRtDestroyCompiledModel(m); }
    };
    std::unique_ptr<LiteRtModelT, Close> model_;                   // order: the ports go first, the model last
    std::unique_ptr<LiteRtCompiledModelT, Close> compiled_;
    std::vector<std::unique_ptr<Port>> in_, out_;
    std::vector<LiteRtTensorBuffer> in_list_, out_list_;
};

} // namespace

std::unique_ptr<Runner> openLiteRt(const std::string& path, Way way, int threads, const NetHost& host, std::string& problem) {
    std::vector<std::string> files{netFile(path, way.bytes)};
    if (way.chip == Chip::NPU) {                // compiled ahead: no compilation here that could fail or take seconds
        const std::string ready = readyFile(path, way.bytes, chipNames().model);       // for example "SM8750", since Android 12
        if (!ready.empty() && access(ready.c_str(), R_OK) == 0) files.insert(files.begin(), ready);
    }
    for (const std::string& file : files) {
        try {
            return std::make_unique<LiteRtRunner>(path, file, way, threads, host);
        } catch (const Problem& p) {
            problem += (problem.empty() ? "" : ", ") + p.text;
        } catch (const std::exception& e) {
            problem += (problem.empty() ? "" : ", ") + std::string(e.what());
        }
    }
    return nullptr;
}

} // namespace miles
