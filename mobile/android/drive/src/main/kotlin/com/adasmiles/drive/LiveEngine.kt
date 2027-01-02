package com.adasmiles.drive

import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.drive.camera.Frame
import com.adasmiles.engine.Demo
import com.adasmiles.engine.DriveNets
import com.adasmiles.engine.Engine
import com.adasmiles.engine.Networks
import com.adasmiles.engine.OffRoadCore
import com.adasmiles.engine.Source
import java.io.Closeable

/** Something that is shown and measured: the live drive or the demo. */
internal interface LiveSource : Closeable {
    fun reading(seconds: Double): Reading?
    /** For the 3D view; null in tests. */
    val scene: Source?
}

/** The part of [Engine] the services use. An interface, so tests run without the native library. */
internal interface LiveEngine : LiveSource {
    fun start(nets: DriveNets, threads: Int): Boolean
    fun configure(car: CarProfile, settings: Settings)
    fun tier(tier: Int, street: Int)
    /** Whether the phone has room for a chip that was left because of the heat. */
    fun cool(yes: Boolean) = Unit
    /** See [Engine.cameraOnly]. */
    fun cameraOnly(road: String, threads: Int): Boolean
    /** See [Engine.offRoad]. */
    val offRoad: OffRoadCore
    fun imu(nanos: Long, ax: Float, ay: Float, az: Float, gx: Float, gy: Float, gz: Float)
    fun gps(nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float, heading: Float, accuracy: Float, speedAccuracy: Float)
    fun pressure(nanos: Long, hpa: Float)
    fun picture(frame: Frame): Boolean
    fun pose(): FloatArray?
    fun restorePose(pose: FloatArray)
    fun recalibrate()
    fun startTrip(path: String, info: String): Boolean
    fun stopTrip(): Boolean
}

internal class NativeEngine(private val engine: Engine = Engine()) : LiveEngine {
    override val scene: Source get() = engine
    override fun reading(seconds: Double) = engine.reading(seconds)
    override fun start(nets: DriveNets, threads: Int) = engine.start(nets, threads)
    override fun configure(car: CarProfile, settings: Settings) = engine.configure(car, settings)
    override fun tier(tier: Int, street: Int) = engine.tier(tier, street)
    override fun cameraOnly(road: String, threads: Int) = engine.cameraOnly(road, threads)
    override val offRoad get() = engine.offRoad
    override fun cool(yes: Boolean) = Networks.phoneCool(yes)
    override fun imu(nanos: Long, ax: Float, ay: Float, az: Float, gx: Float, gy: Float, gz: Float) = engine.imu(nanos, ax, ay, az, gx, gy, gz)
    override fun gps(nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float, heading: Float, accuracy: Float, speedAccuracy: Float) =
        engine.gps(nanos, lat, lon, altitude, speed, heading, accuracy, speedAccuracy)
    override fun pressure(nanos: Long, hpa: Float) = engine.pressure(nanos, hpa)
    override fun picture(frame: Frame) = with(frame) {
        engine.picture(nanos, y, u, v, yStride, uvStride, uvStep, width, height, rotation, lens.fx, lens.fy, lens.cx, lens.cy, exposureNanos, readoutNanos)
    }
    override fun pose() = engine.pose()
    override fun restorePose(pose: FloatArray) = engine.restorePose(pose)
    override fun recalibrate() = engine.recalibrate()
    override fun startTrip(path: String, info: String) = engine.startTrip(path, info)
    override fun stopTrip() = engine.stopTrip()
    override fun close() = engine.close()
}

internal class DemoSource(private val demo: Demo = Demo()) : LiveSource {
    override val scene: Source get() = demo
    override fun reading(seconds: Double) = demo.reading(seconds)
    override fun close() = demo.close()
}
