package com.adasmiles.engine

import android.content.res.AssetManager
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.LivePacket
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import java.io.Closeable
import java.nio.ByteBuffer
import java.util.concurrent.locks.ReentrantReadWriteLock
import kotlin.concurrent.read
import kotlin.concurrent.write

/** The live drive, the demo or a recorded trip. Safe to use from several threads, also while closing. */
sealed class Source(private var handle: Long) : Closeable {
    private val lock = ReentrantReadWriteLock()

    /** Runs `block` while the native object is guaranteed to exist. */
    internal fun <T> use(closed: T, block: (Long) -> T): T = lock.read { if (handle == 0L) closed else block(handle) }

    /** `seconds`: elapsedRealtimeNanos / 1e9 for the live drive, otherwise time since the start. */
    fun reading(seconds: Double): Reading? {
        val packet = DoubleArray(LivePacket.SIZE)
        return if (use(false) { Native.sourceState(it, seconds, packet) }) LivePacket.read(packet) else null
    }

    override fun close() = lock.write {
        if (handle != 0L) Native.sourceDestroy(handle)
        handle = 0
    }
}

/** Files of the neural networks of a drive, empty = without it. */
data class DriveNets(
    /** Road users and traffic lights, and the signs. */
    val users: String = "", val signs: String = "",
    /** Which way a road user faces, and the street around. */
    val facing: String = "", val scene: String = "",
    /** Road users per picture that the facing network looks at. */
    val closerLooks: Int = 8,
)

class Engine : Source(Native.engineCreate()) {
    /** False if the network for road users or signs could not be loaded. Whatever does not need them works all the same. */
    fun start(nets: DriveNets, threads: Int) = use(false) { Native.engineStart(it, nets.users, nets.signs, nets.facing, nets.scene, nets.closerLooks, threads) }

    fun configure(car: CarProfile, s: Settings) = use(Unit) {
        fun on(b: Boolean) = if (b) 1f else 0f
        Native.engineConfigure(
            it, floatArrayOf(car.widthM.toFloat(), car.lensToBumperM.toFloat(), car.lensOffsetM.toFloat()),
            floatArrayOf(s.sensitivity, s.speedMarginKmh / 3.6f, on(s.warnClosingIn), on(s.warnTooClose), on(s.warnPerson),
                on(s.warnSpeeding), on(s.warnLaneDrift), on(s.warnLeadMoved)),
        )
        Native.engineSurroundings(it, s.surroundings)
    }

    /** 0..2 each. `street`: for the network that sees the street around; it never works more than the others. */
    fun tier(tier: Int, street: Int = tier) = use(Unit) { Native.engineTier(it, tier, street) }

    /**
     * Own movement from the camera alone, with the road network at `road`; empty = from the sensors again. Takes up to some
     * seconds. False if the network cannot be used: then nothing changes.
     */
    fun cameraOnly(road: String, threads: Int) = use(false) { Native.engineCameraOnly(it, road, threads) }

    /** Axes fixed to the upright camera picture: x forward, y right, z down. SI units. */
    fun imu(nanos: Long, ax: Float, ay: Float, az: Float, gx: Float, gy: Float, gz: Float) =
        use(Unit) { Native.engineImu(it, nanos, ax, ay, az, gx, gy, gz) }

    /** Heading in radians clockwise from north; NaN = missing. */
    fun gps(nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float, heading: Float, accuracy: Float, speedAccuracy: Float) =
        use(Unit) { Native.engineGps(it, nanos, lat, lon, altitude, speed, heading, accuracy, speedAccuracy) }

    fun pressure(nanos: Long, hpa: Float) = use(Unit) { Native.enginePressure(it, nanos, hpa) }

    /**
     * Analyses one picture and returns when finished. Buffers must be direct.
     * fx..cy belong to the upright picture (after turning by `rotation`). `exposure` and `readout` of the whole
     * picture in nanoseconds, 0 = not known.
     */
    fun picture(nanos: Long, y: ByteBuffer, u: ByteBuffer, v: ByteBuffer, yStride: Int, uvStride: Int, uvStep: Int,
                width: Int, height: Int, rotation: Int, fx: Float, fy: Float, cx: Float, cy: Float, exposure: Long = 0, readout: Long = 0) =
        use(false) { Native.enginePicture(it, nanos, y, u, v, yStride, uvStride, uvStep, width, height, rotation, fx, fy, cx, cy, exposure, readout) }

    /** Pitch, yaw, roll, height, progress, valid (0/1): to keep between trips. */
    fun pose(): FloatArray? = use(null) { Native.enginePose(it) }
    fun restorePose(pose: FloatArray) { if (pose.size == 6) use(Unit) { Native.engineRestorePose(it, pose) } }
    fun recalibrate() = use(Unit) { Native.engineRecalibrate(it) }
    fun startTrip(path: String, info: String) = use(false) { Native.engineStartTrip(it, path, info) }
    fun stopTrip() = use(false) { Native.engineStopTrip(it) }

    /** The off-road mode. Asking and telling it anything while it is off does no harm. */
    val offRoad: OffRoadCore = OffRoadEngine(this)
}

class Demo(seed: Int = 1) : Source(Native.demoCreate(seed))

class RecordedTrip private constructor(handle: Long) : Source(handle) {
    val duration get() = use(0f) { Native.tripDuration(it) }
    val info get() = use("") { Native.tripInfo(it) }

    data class Moment(val seconds: Float, val kind: AlertKind)
    fun moments(): List<Moment> = use(FloatArray(0)) { Native.tripMoments(it) }.toList().chunked(2)
        .map { Moment(it[0], AlertKind.entries.getOrElse(it[1].toInt()) { AlertKind.NONE }) }

    companion object {
        /** null if the file is missing or unreadable. */
        fun open(path: String): RecordedTrip? = Native.tripOpen(path).let { if (it == 0L) null else RecordedTrip(it) }
        fun export(from: String, to: String, keepPlaces: Boolean, begin: Float = 0f, end: Float = Float.MAX_VALUE) =
            Native.tripExport(from, to, keepPlaces, begin, end)
    }
}

/** What the 3D view shows; may be changed from any thread. */
data class ViewLook(
    val angle: Int = 0, val night: Boolean = true, val paint: Int = 0, val detail: Int = 1, val surroundings: Boolean = true,
    val coverLeft: Float = 0f, val coverTop: Float = 0f, val coverRight: Float = 0f, val coverBottom: Float = 0f,
)

/** The 3D view. Every method belongs to the GL thread. */
class SceneView(assets: AssetManager) {
    private var handle = Native.viewCreate(assets)
    fun init() = handle != 0L && Native.viewInit(handle)
    fun contextLost() { if (handle != 0L) Native.viewContextLost(handle) }
    fun draw(source: Source?, seconds: Double, look: ViewLook, width: Int, height: Int, dt: Float) {
        if (handle == 0L) return
        fun d(s: Long) = Native.viewDraw(handle, s, seconds, look.angle, look.night, look.paint, look.detail, look.surroundings,
            look.coverLeft, look.coverTop, look.coverRight, look.coverBottom, width, height, dt)
        if (source == null) d(0) else source.use(Unit) { d(it) }
    }
    fun destroy() { if (handle != 0L) Native.viewDestroy(handle); handle = 0 }

    companion object { val paintCount get() = Native.paintCount() }
}
