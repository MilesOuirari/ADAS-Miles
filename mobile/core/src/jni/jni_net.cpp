/// Link between Native.kt and the choice of chips for the neural networks. No C++ exception may leave this file.

#include "miles/log.hpp"
#include "miles/net.hpp"
#include <cmath>
#include <cstdio>
#include <exception>
#include <jni.h>
#include <sstream>

using namespace miles;

namespace {

/// Paths of the app's own folders and texts made by this library are plain ASCII.
std::string text(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* p = env->GetStringUTFChars(s, nullptr);
    const std::string t = p ? p : "";
    if (p) env->ReleaseStringUTFChars(s, p);
    return t;
}

/// Tables cross as text: one line per row, fields separated by tabs. Messages of drivers may contain anything.
std::string clean(std::string s) {
    for (char& c : s) if (c < ' ' || c > '~') c = ' ';
    return s;
}

std::string number(float v) {
    char t[32];
    std::snprintf(t, sizeof(t), "%.4g", std::isfinite(v) ? static_cast<double>(v) : -1.0);
    return t;
}

std::string lines(const std::vector<NetTrial::Result>& results) {
    std::string t;
    for (const NetTrial::Result& r : results)
        t += clean(r.net) + "\t" + r.way + "\t" + (r.chosen ? "1" : "0") + "\t" + number(r.open_ms) + "\t" + number(r.first_ms) + "\t" +
             number(r.ms) + "\t" + number(r.error) + "\t" + number(r.again_ms) + "\t" + number(r.own_mb) + "\t" + number(r.phone_mb) + "\t" +
             clean(r.problem) + "\n";
    return t;
}

std::string lines(const std::vector<NetStatus>& nets) {
    std::string t;
    for (const NetStatus& s : nets) t += clean(s.net) + "\t" + s.way + "\t" + number(s.ms) + "\t" + number(s.per_second) + "\n";
    return t;
}

template <class F>
jstring table(JNIEnv* env, const char* what, F&& rows) {
    std::string t;
    try { t = rows(); }
    catch (const std::exception& e) { logError("%s: %s", what, e.what()); }
    catch (...) { logError("%s: unknown error", what); }
    return env->NewStringUTF(t.c_str());
}

} // namespace

#define JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_adasmiles_engine_Native_##name

JNI(void, netHost)(JNIEnv* env, jobject, jstring libraries, jstring state, jstring build) {
    try { setNetHost({text(env, libraries), text(env, state), text(env, build)}); }
    catch (const std::exception& e) { logError("netHost: %s", e.what()); }
}

JNI(void, netPhoneCool)(JNIEnv*, jobject, jboolean cool) { setPhoneCool(cool); }

JNI(void, netsCareful)(JNIEnv*, jobject, jboolean careful) { setNetsCareful(careful); }

JNI(jstring, netStatus)(JNIEnv* env, jobject) {
    return table(env, "netStatus", [] { return lines(netStatus()); });
}

JNI(jboolean, netTrialNeeded)(JNIEnv* env, jobject, jstring path) {
    try { return NetTrial::needed(text(env, path)); }
    catch (const std::exception& e) { logError("netTrialNeeded: %s", e.what()); }
    return false;
}

JNI(void, netTrialForget)(JNIEnv* env, jobject, jstring path) {
    try { NetTrial::forget(text(env, path)); }
    catch (const std::exception& e) { logError("netTrialForget: %s", e.what()); }
}


JNI(void, netTrialDie)(JNIEnv*, jobject) { NetTrial::die(); }

JNI(jstring, netDrivers)(JNIEnv* env, jobject) {
    return table(env, "netDrivers", [] {
        std::string t;
        for (const std::string& line : NetTrial::drivers()) t += clean(line) + "\n";
        return t;
    });
}

JNI(jstring, netTrial)(JNIEnv* env, jobject, jstring path, jint threads, jfloat seconds, jboolean all) {
    return table(env, "netTrial", [&] {
        return lines(NetTrial::run(text(env, path), threads, seconds, all));
    });
}

JNI(jstring, netResults)(JNIEnv* env, jobject, jstring path) {
    return table(env, "netResults", [&] { return lines(NetTrial::results(text(env, path))); });
}

/// `loads`: one line per network with path, passes per second and "1" if it must stay on the CPU, separated by tabs.
JNI(jstring, netTogether)(JNIEnv* env, jobject, jstring loads, jint threads, jfloat seconds) {
    return table(env, "netTogether", [&] {
        std::vector<NetLoad> all;
        std::istringstream rows(text(env, loads));
        NetLoad load;
        int slow = 0;
        while (std::getline(rows, load.path, '\t') && rows >> load.per_second >> slow >> std::ws) {
            load.highest = slow ? Chip::CPU : Chip::NPU;
            all.push_back(load);
        }
        return lines(NetTrial::together(all, threads, seconds));
    });
}
