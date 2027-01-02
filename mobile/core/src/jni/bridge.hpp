#ifndef MILES_JNI_BRIDGE_HPP
#define MILES_JNI_BRIDGE_HPP

/// @file bridge.hpp
/// @brief What all files between Native.kt and the core share.

#include "miles/demo.hpp"
#include "miles/engine.hpp"
#include "miles/log.hpp"
#include "miles/trip.hpp"
#include <atomic>
#include <exception>
#include <jni.h>
#include <memory>
#include <string>
#include <vector>

namespace miles::jni {

/// Common owner of all sources, so one handle type is enough.
struct Holder {
    std::unique_ptr<Engine>     engine;
    std::unique_ptr<DemoDrive>  demo;
    std::unique_ptr<TripReader> trip;
    std::atomic<int> picture_w{1}, picture_h{1};
    StateSource* source() const {
        if (engine) return engine.get();
        if (demo) return demo.get();
        return trip.get();
    }
};

inline Holder* holder(jlong h) { return reinterpret_cast<Holder*>(h); }
inline Engine* engine(jlong h) { return h ? holder(h)->engine.get() : nullptr; }
inline double  seconds(jlong nanos) { return static_cast<double>(nanos) * 1e-9; }

/// Java stores text as UTF-16. The functions of JNI for UTF-8 use a variant that differs for emoji.
inline std::string text(JNIEnv* env, jstring s) {
    if (!s) return {};
    std::vector<jchar> in(static_cast<size_t>(env->GetStringLength(s)));
    env->GetStringRegion(s, 0, static_cast<jsize>(in.size()), in.data());
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        uint32_t c = in[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < in.size() && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (in[++i] - 0xDC00u);
        else if (c >= 0xD800 && c < 0xE000) c = '?';
        const auto more = [&](int shift) { out += static_cast<char>(0x80 | ((c >> shift) & 0x3F)); };
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); more(0); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | (c >> 12)); more(6); more(0); }
        else { out += static_cast<char>(0xF0 | (c >> 18)); more(12); more(6); more(0); }
    }
    return out;
}

template <class F, class R>
R guard(const char* what, R failed, F&& f) {
    try { return f(); }
    catch (const std::exception& e) { logError("%s: %s", what, e.what()); }
    catch (...) { logError("%s: unknown error", what); }
    return failed;
}

inline jfloatArray floats(JNIEnv* env, const std::vector<float>& v) {
    jfloatArray a = env->NewFloatArray(static_cast<jsize>(v.size()));
    if (a && !v.empty()) env->SetFloatArrayRegion(a, 0, static_cast<jsize>(v.size()), v.data());
    return a;
}

} // namespace miles::jni

#define JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_adasmiles_engine_Native_##name

#endif
