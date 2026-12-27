/// Link between Native.kt and the core. Checks every argument that comes from
/// Kotlin; no C++ exception may leave this file.

#include "miles/demo.hpp"
#include "miles/engine.hpp"
#include "miles/live_view.hpp"
#include "miles/log.hpp"
#include "miles/packet.hpp"
#include "miles/trip.hpp"

#include <android/asset_manager_jni.h>
#include <atomic>
#include <cmath>
#include <exception>
#include <jni.h>

using namespace miles;

namespace {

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

struct View {
    jobject   assets = nullptr;        // keeps the AssetManager alive
    std::unique_ptr<LiveView> view;
    LiveState state;                   // reused, GL thread only
};

Holder* holder(jlong h) { return reinterpret_cast<Holder*>(h); }
Engine* engine(jlong h) { return h ? holder(h)->engine.get() : nullptr; }
double  seconds(jlong nanos) { return static_cast<double>(nanos) * 1e-9; }

std::string text(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return r;
}

template <class F, class R>
R guard(const char* what, R failed, F&& f) {
    try { return f(); }
    catch (const std::exception& e) { logError("%s: %s", what, e.what()); }
    catch (...) { logError("%s: unknown error", what); }
    return failed;
}

jfloatArray floats(JNIEnv* env, const std::vector<float>& v) {
    jfloatArray a = env->NewFloatArray(static_cast<jsize>(v.size()));
    if (a && !v.empty()) env->SetFloatArrayRegion(a, 0, static_cast<jsize>(v.size()), v.data());
    return a;
}

/// Address of a direct buffer that holds at least `need` bytes.
const uint8_t* plane(JNIEnv* env, jobject buffer, int64_t need) {
    if (!buffer || need <= 0) return nullptr;
    const void* p = env->GetDirectBufferAddress(buffer);
    return p && env->GetDirectBufferCapacity(buffer) >= need ? static_cast<const uint8_t*>(p) : nullptr;
}

} // namespace

#define JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_adasmiles_engine_Native_##name

JNI(jlong, engineCreate)(JNIEnv*, jobject) {
    return guard("engineCreate", jlong{0}, [] {
        auto h = std::make_unique<Holder>();
        h->engine = std::make_unique<Engine>();
        return reinterpret_cast<jlong>(h.release());
    });
}

JNI(jboolean, engineStart)(JNIEnv* env, jobject, jlong h, jstring detector, jstring signs, jint threads) {
    return guard("engineStart", jboolean{false}, [&]() -> jboolean {
        EngineConfig c;
        c.detector_model = text(env, detector);
        c.sign_model = text(env, signs);
        c.threads = threads < 1 ? 1 : threads > 8 ? 8 : threads;
        return engine(h) && engine(h)->start(c);
    });
}

JNI(void, engineConfigure)(JNIEnv* env, jobject, jlong h, jfloatArray car, jfloatArray warn) {
    guard("engineConfigure", 0, [&] {
        float c[3], w[8];
        if (!engine(h) || env->GetArrayLength(car) != 3 || env->GetArrayLength(warn) != 8) return 0;
        env->GetFloatArrayRegion(car, 0, 3, c);
        env->GetFloatArrayRegion(warn, 0, 8, w);
        VehicleShape v;
        v.width = c[0]; v.lens_to_bumper = c[1]; v.lens_offset = c[2];
        WarningSettings s;
        s.closing_sensitivity = w[0];
        s.speeding_margin = w[1];
        s.closing_in = w[2] > 0.5f;
        s.too_close = w[3] > 0.5f;
        s.person = w[4] > 0.5f;
        s.speeding = w[5] > 0.5f;
        s.lane_drift = w[6] > 0.5f;
        s.lead_moved = w[7] > 0.5f;
        engine(h)->configure(v, s);
        return 0;
    });
}

JNI(void, engineTier)(JNIEnv*, jobject, jlong h, jint tier) {
    guard("engineTier", 0, [&] { if (engine(h)) engine(h)->setTier(tier); return 0; });
}

JNI(void, engineImu)(JNIEnv*, jobject, jlong h, jlong t, jfloat ax, jfloat ay, jfloat az, jfloat gx, jfloat gy, jfloat gz) {
    guard("engineImu", 0, [&] { if (engine(h)) engine(h)->imu(seconds(t), {ax, ay, az}, {gx, gy, gz}); return 0; });
}

JNI(void, engineGps)(JNIEnv*, jobject, jlong h, jlong t, jdouble lat, jdouble lon, jfloat altitude, jfloat speed,
                     jfloat heading, jfloat accuracy, jfloat speed_accuracy) {
    guard("engineGps", 0, [&] {
        if (!engine(h) || !std::isfinite(lat) || !std::isfinite(lon)) return 0;
        GpsFix f;
        f.t = seconds(t);
        f.lat = lat; f.lon = lon;
        f.has_altitude = std::isfinite(altitude);
        f.has_speed = std::isfinite(speed);
        f.has_heading = std::isfinite(heading);
        if (f.has_altitude) f.altitude = altitude;
        if (f.has_speed) f.speed = speed;
        if (f.has_heading) f.heading = heading;
        if (std::isfinite(accuracy)) f.accuracy = accuracy;
        if (std::isfinite(speed_accuracy)) f.speed_accuracy = speed_accuracy;
        engine(h)->gps(f);
        return 0;
    });
}

JNI(void, enginePressure)(JNIEnv*, jobject, jlong h, jlong t, jfloat hpa) {
    guard("enginePressure", 0, [&] { if (engine(h)) engine(h)->pressure(seconds(t), hpa); return 0; });
}

JNI(jboolean, enginePicture)(JNIEnv* env, jobject, jlong h, jlong t, jobject y, jobject u, jobject v, jint y_stride,
                             jint uv_stride, jint uv_step, jint width, jint height, jint rotation,
                             jfloat fx, jfloat fy, jfloat cx, jfloat cy) {
    return guard("enginePicture", jboolean{false}, [&]() -> jboolean {
        if (!engine(h) || width < 16 || height < 16 || width > 8192 || height > 8192 || y_stride < width ||
            uv_step < 1 || uv_step > 4 || uv_stride < 1 || !(fx > 0) || !(fy > 0)) return false;
        const int64_t rows = height, half = (height + 1) / 2, cols = (width + 1) / 2;
        const int64_t need_uv = (half - 1) * uv_stride + (cols - 1) * uv_step + 1;
        Picture p;
        p.t = seconds(t);
        const bool turned = rotation == 90 || rotation == 270;
        p.cam = {turned ? height : width, turned ? width : height, fx, fy, cx, cy};
        p.rotation = rotation;
        p.width = width; p.height = height;
        p.y = plane(env, y, (rows - 1) * y_stride + width);
        p.u = plane(env, u, need_uv);
        p.v = plane(env, v, need_uv);
        p.y_stride = y_stride; p.uv_stride = uv_stride; p.uv_step = uv_step;
        if (!p.y || !p.u || !p.v) return false;
        holder(h)->picture_w = p.cam.width;
        holder(h)->picture_h = p.cam.height;
        engine(h)->picture(p);
        return true;
    });
}

JNI(jfloatArray, enginePose)(JNIEnv* env, jobject, jlong h) {
    return guard("enginePose", jfloatArray{}, [&]() -> jfloatArray {
        if (!engine(h)) return nullptr;
        const CameraPose p = engine(h)->pose();
        return floats(env, {p.pitch, p.yaw, p.roll, p.height, p.progress, p.valid ? 1.0f : 0.0f});
    });
}

JNI(void, engineRestorePose)(JNIEnv* env, jobject, jlong h, jfloatArray a) {
    guard("engineRestorePose", 0, [&] {
        float v[6];
        if (!engine(h) || env->GetArrayLength(a) != 6) return 0;
        env->GetFloatArrayRegion(a, 0, 6, v);
        for (float x : v) if (!std::isfinite(x)) return 0;
        CameraPose p;
        p.pitch = v[0]; p.yaw = v[1]; p.roll = v[2]; p.height = v[3]; p.progress = v[4]; p.valid = v[5] > 0.5f;
        engine(h)->restorePose(p);
        return 0;
    });
}

JNI(void, engineRecalibrate)(JNIEnv*, jobject, jlong h) {
    guard("engineRecalibrate", 0, [&] { if (engine(h)) engine(h)->recalibrate(); return 0; });
}

JNI(jboolean, engineStartTrip)(JNIEnv* env, jobject, jlong h, jstring path, jstring info) {
    return guard("engineStartTrip", jboolean{false}, [&]() -> jboolean {
        return engine(h) && engine(h)->startTrip(text(env, path), text(env, info));
    });
}

JNI(jboolean, engineStopTrip)(JNIEnv*, jobject, jlong h) {
    return guard("engineStopTrip", jboolean{false}, [&]() -> jboolean { return engine(h) && engine(h)->stopTrip(); });
}

JNI(jlong, demoCreate)(JNIEnv*, jobject, jint seed) {
    return guard("demoCreate", jlong{0}, [&] {
        auto h = std::make_unique<Holder>();
        h->demo = std::make_unique<DemoDrive>(static_cast<uint32_t>(seed));
        return reinterpret_cast<jlong>(h.release());
    });
}

JNI(jlong, tripOpen)(JNIEnv* env, jobject, jstring path) {
    return guard("tripOpen", jlong{0}, [&]() -> jlong {
        auto h = std::make_unique<Holder>();
        h->trip = std::make_unique<TripReader>();
        if (!h->trip->open(text(env, path))) return 0;
        return reinterpret_cast<jlong>(h.release());
    });
}

JNI(jfloat, tripDuration)(JNIEnv*, jobject, jlong h) {
    return guard("tripDuration", 0.0f, [&] { return h && holder(h)->trip ? holder(h)->trip->duration() : 0.0f; });
}

JNI(jstring, tripInfo)(JNIEnv* env, jobject, jlong h) {
    return guard("tripInfo", jstring{}, [&] {
        std::string s = h && holder(h)->trip ? holder(h)->trip->info() : "";
        // NewStringUTF needs valid modified UTF-8; a damaged file must not crash the app.
        for (char& c : s) if (static_cast<unsigned char>(c) >= 0x80 || c == 0) c = '?';
        return env->NewStringUTF(s.c_str());
    });
}

JNI(jfloatArray, tripMoments)(JNIEnv* env, jobject, jlong h) {
    return guard("tripMoments", jfloatArray{}, [&] {
        std::vector<float> v;
        if (h && holder(h)->trip)
            for (const TripReader::Moment& m : holder(h)->trip->moments()) { v.push_back(m.t); v.push_back(static_cast<float>(m.kind)); }
        return floats(env, v);
    });
}

JNI(jboolean, tripExport)(JNIEnv* env, jobject, jstring from, jstring to, jboolean places, jfloat begin, jfloat end) {
    return guard("tripExport", jboolean{false}, [&]() -> jboolean {
        return TripReader::exportCopy(text(env, from), text(env, to), places, begin, end);
    });
}

JNI(jboolean, sourceState)(JNIEnv* env, jobject, jlong h, jdouble t, jdoubleArray packet) {
    return guard("sourceState", jboolean{false}, [&]() -> jboolean {
        if (!h || !holder(h)->source() || env->GetArrayLength(packet) < kPacketSize) return false;
        LiveState s;
        if (!holder(h)->source()->stateAt(t, s)) return false;
        double out[kPacketSize];
        pack(s, holder(h)->picture_w, holder(h)->picture_h, out);
        env->SetDoubleArrayRegion(packet, 0, kPacketSize, out);
        return true;
    });
}

JNI(void, sourceDestroy)(JNIEnv*, jobject, jlong h) {
    guard("sourceDestroy", 0, [&] { delete holder(h); return 0; });
}

JNI(jlong, viewCreate)(JNIEnv* env, jobject, jobject assets) {
    return guard("viewCreate", jlong{0}, [&]() -> jlong {
        auto v = std::make_unique<View>();
        v->assets = env->NewGlobalRef(assets);
        AAssetManager* manager = AAssetManager_fromJava(env, v->assets);
        if (!manager) { env->DeleteGlobalRef(v->assets); return 0; }
        v->view = std::make_unique<LiveView>([manager](const std::string& name, std::vector<uint8_t>& data) {
            AAsset* a = AAssetManager_open(manager, name.c_str(), AASSET_MODE_BUFFER);
            if (!a) return false;
            data.resize(static_cast<size_t>(AAsset_getLength64(a)));
            const bool ok = data.empty() || AAsset_read(a, data.data(), data.size()) == static_cast<int>(data.size());
            AAsset_close(a);
            return ok;
        });
        return reinterpret_cast<jlong>(v.release());
    });
}

JNI(jboolean, viewInit)(JNIEnv*, jobject, jlong h) {
    return guard("viewInit", jboolean{false}, [&]() -> jboolean { return reinterpret_cast<View*>(h)->view->init(); });
}

JNI(void, viewContextLost)(JNIEnv*, jobject, jlong h) {
    guard("viewContextLost", 0, [&] { reinterpret_cast<View*>(h)->view->contextLost(); return 0; });
}

JNI(void, viewDraw)(JNIEnv*, jobject, jlong h, jlong source, jdouble t, jint angle, jboolean night, jint paint, jint detail,
                    jfloat left, jfloat top, jfloat right, jfloat bottom, jint width, jint height, jfloat dt) {
    guard("viewDraw", 0, [&] {
        View* v = reinterpret_cast<View*>(h);
        ViewOptions o;
        o.angle = angle >= 0 && angle < static_cast<int>(ViewAngle::COUNT) ? static_cast<ViewAngle>(angle) : ViewAngle::CHASE;
        o.night = night;
        o.paint = paint;
        o.detail = detail;
        o.cover_left = left; o.cover_top = top; o.cover_right = right; o.cover_bottom = bottom;
        StateSource* s = source ? holder(source)->source() : nullptr;
        const bool known = s && s->stateAt(t, v->state);
        v->view->draw(known ? &v->state : nullptr, o, width, height, dt);
        return 0;
    });
}

JNI(void, viewDestroy)(JNIEnv* env, jobject, jlong h) {
    guard("viewDestroy", 0, [&] {
        View* v = reinterpret_cast<View*>(h);
        if (!v) return 0;
        v->view.reset();
        env->DeleteGlobalRef(v->assets);
        delete v;
        return 0;
    });
}

JNI(jint, paintCount)(JNIEnv*, jobject) { return LiveView::paintCount(); }
