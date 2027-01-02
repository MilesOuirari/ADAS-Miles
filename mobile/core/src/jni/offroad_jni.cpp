/// Link between Native.kt and the off-road mode of the engine. While the mode is off everything answers null or false.

#include "bridge.hpp"
#include "offroad_arrays.hpp"
#include <algorithm>
#include <cmath>

using namespace miles;
using namespace miles::jni;

namespace {

/// SLAM may carry tilt, place and way back only after it has reached its limits on recorded drives, see docs/offroad.md.
/// Until then it runs for the recorder alone, and the driver gets what GPS and the motion sensors know.
constexpr bool kTrustSlam = false;

std::shared_ptr<OffRoad> mode(jlong h) { return engine(h) ? engine(h)->offRoad() : nullptr; }

/// What the last drive learned. Nothing of it is used if it makes no sense.
void take(JNIEnv* env, jfloatArray kept, OffRoadConfig& c) {
    if (!kept) return;
    std::vector<float> v(static_cast<size_t>(env->GetArrayLength(kept)));
    env->GetFloatArrayRegion(kept, 0, static_cast<jsize>(v.size()), v.data());
    SlamSetup slam;
    TiltZero  zero;
    if (takeOffRoad(v.data(), static_cast<int>(v.size()), slam, zero)) { c.slam = slam; c.zero = zero; }
}

jdoubleArray doubles(JNIEnv* env, const double* v, size_t n) {
    jdoubleArray a = env->NewDoubleArray(static_cast<jsize>(n));
    if (a) env->SetDoubleArrayRegion(a, 0, static_cast<jsize>(n), v);
    return a;
}

} // namespace

JNI(jboolean, engineOffRoad)(JNIEnv* env, jobject, jlong h, jboolean on, jboolean keep_way, jstring way_file, jstring ground_model, jfloatArray kept, jint threads) {
    return guard("engineOffRoad", jboolean{false}, [&]() -> jboolean {
        if (!engine(h)) return false;
        if (!on) return engine(h)->setOffRoad(nullptr, keep_way);
        OffRoadConfig c;
        c.way_file = text(env, way_file);
        c.ground_model = text(env, ground_model);
        c.threads = std::clamp<int>(threads, 1, 8);
        c.trust_slam = kTrustSlam;
        c.same_drive = keep_way;                    // here it says whether the way in the file belongs to this drive
        take(env, kept, c);
        return engine(h)->setOffRoad(&c, true);
    });
}

JNI(void, engineRawSensor)(JNIEnv*, jobject, jlong h, jlong t, jint kind, jfloat x, jfloat y, jfloat z) {
    guard("engineRawSensor", 0, [&] {
        if (!engine(h) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return 0;
        if (kind == 0) engine(h)->accel(seconds(t), {x, y, z});
        else if (kind == 1) engine(h)->gyro(seconds(t), {x, y, z});
        return 0;
    });
}

JNI(jdoubleArray, engineOffRoadAt)(JNIEnv* env, jobject, jlong h, jlong t) {
    return guard("engineOffRoadAt", jdoubleArray{}, [&]() -> jdoubleArray {
        const auto o = mode(h);
        OffRoadState s;
        if (!o || !o->at(seconds(t), s)) return nullptr;
        double out[OR_SIZE];
        packOffRoad(s, out);
        return doubles(env, out, OR_SIZE);
    });
}

JNI(jdoubleArray, engineSlamRow)(JNIEnv* env, jobject, jlong h, jlong t) {
    return guard("engineSlamRow", jdoubleArray{}, [&]() -> jdoubleArray {
        const auto o = mode(h);
        OffRoadState s;
        if (!o || !o->at(seconds(t), s) || s.pose.state == SlamState::OFF) return nullptr;
        const auto row = slamRow(s.pose);
        return doubles(env, row.data(), row.size());
    });
}

JNI(jfloatArray, engineWayLine)(JNIEnv* env, jobject, jlong h, jint known) {
    return guard("engineWayLine", jfloatArray{}, [&]() -> jfloatArray {
        const auto o = mode(h);
        const auto line = o ? o->line() : nullptr;
        return line && !line->points.empty() ? floats(env, wayNumbers(*line, known)) : nullptr;
    });
}

JNI(jbyteArray, engineTerrain)(JNIEnv* env, jobject, jlong h, jlong t) {
    return guard("engineTerrain", jbyteArray{}, [&]() -> jbyteArray {
        const auto o = mode(h);
        const auto sheet = o ? o->terrain() : nullptr;
        OffRoadState s;
        if (!sheet || !o->at(seconds(t), s)) return nullptr;
        // Made with other axes than the present pose, or nobody knows where the car is in it.
        if (s.pose.state == SlamState::OFF || s.pose.state == SlamState::LOST || s.pose.piece != sheet->piece || s.pose.resized != sheet->resized) return nullptr;
        const std::vector<uint8_t> bytes = groundBytes(terrainAhead(*sheet, s.pose));
        if (bytes.empty()) return nullptr;
        jbyteArray a = env->NewByteArray(static_cast<jsize>(bytes.size()));
        if (a) env->SetByteArrayRegion(a, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
        return a;
    });
}

JNI(jboolean, engineTiltZero)(JNIEnv*, jobject, jlong h, jlong t) {
    return guard("engineTiltZero", jboolean{false}, [&]() -> jboolean { const auto o = mode(h); return o && o->zeroNow(seconds(t)); });
}

JNI(void, engineWayBack)(JNIEnv*, jobject, jlong h, jboolean on) {
    guard("engineWayBack", 0, [&] { if (const auto o = mode(h)) o->goBack(on); return 0; });
}

JNI(void, engineNewWay)(JNIEnv*, jobject, jlong h) {
    guard("engineNewWay", 0, [&] { if (const auto o = mode(h)) o->newWay(); return 0; });
}

JNI(jfloatArray, engineOffRoadKept)(JNIEnv* env, jobject, jlong h) {
    return guard("engineOffRoadKept", jfloatArray{}, [&]() -> jfloatArray {
        const auto o = mode(h);
        if (!o) return nullptr;
        std::vector<float> v(kOffRoadKept);
        keepOffRoad(o->setup(), o->zero(), v.data());
        return floats(env, v);
    });
}
