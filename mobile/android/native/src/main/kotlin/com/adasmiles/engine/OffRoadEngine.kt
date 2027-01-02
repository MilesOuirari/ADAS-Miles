package com.adasmiles.engine

import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.OffRoadPacket
import com.adasmiles.contracts.WayPicture

/**
 * The off-road mode of an [Engine]: tilt meter, place without GPS, way back, ground ahead. `nanos`: elapsedRealtimeNanos.
 * While the mode is off everything answers null or false. An interface, so the services can be tested without the native library.
 */
interface OffRoadCore {
    /**
     * Switches the mode on, or on again with other files. `wayFile`: an older way in it goes on after a gap; empty = only in memory.
     * `sameDrive`: wherever the car is now. Else a new way begins far away from the old one and where the old one began.
     * `ground`: the network for the ground, empty = without it. `kept`: what [kept] gave at the end of another drive.
     * Takes up to some seconds. Ends the movement from the camera alone.
     */
    fun start(wayFile: String, sameDrive: Boolean, ground: String, kept: FloatArray?, threads: Int): Boolean
    /** `keepWay`: the file of the way stays. */
    fun stop(keepWay: Boolean)

    /** As the sensors deliver them, 200 per second. Axes as in [Engine.imu]. */
    fun accel(nanos: Long, x: Float, y: Float, z: Float)
    fun gyro(nanos: Long, x: Float, y: Float, z: Float)

    fun at(nanos: Long): OffRoadPacket.Moment?
    /** One line of slam.csv. */
    fun slamRow(nanos: Long): DoubleArray?
    /** `before`: what this gave last time. */
    fun way(before: WayPicture?): WayPicture?
    fun ground(nanos: Long): GroundPicture?
    fun zeroTilt(nanos: Long): Boolean
    fun goBack(on: Boolean)
    /** Forgets the recorded way, its file too, and begins a new one here. Everything else goes on. */
    fun newWay()
    /** To keep between drives, for the same car and position in the holder. */
    fun kept(): FloatArray?
}

internal class OffRoadEngine(private val engine: Engine) : OffRoadCore {
    override fun start(wayFile: String, sameDrive: Boolean, ground: String, kept: FloatArray?, threads: Int) =
        engine.use(false) { Native.engineOffRoad(it, true, sameDrive, wayFile, ground, kept?.takeIf { k -> k.size == OffRoadPacket.KEPT }, threads) }
    override fun stop(keepWay: Boolean) { engine.use(false) { Native.engineOffRoad(it, false, keepWay, "", "", null, 1) } }
    override fun accel(nanos: Long, x: Float, y: Float, z: Float) = engine.use(Unit) { Native.engineRawSensor(it, nanos, 0, x, y, z) }
    override fun gyro(nanos: Long, x: Float, y: Float, z: Float) = engine.use(Unit) { Native.engineRawSensor(it, nanos, 1, x, y, z) }
    override fun at(nanos: Long) = engine.use(null) { Native.engineOffRoadAt(it, nanos) }?.let(OffRoadPacket::read)
    override fun slamRow(nanos: Long) = engine.use(null) { Native.engineSlamRow(it, nanos) }
    override fun way(before: WayPicture?) = engine.use(null) { Native.engineWayLine(it, before?.version ?: -1) }?.let { OffRoadPacket.way(it, before) }
    override fun ground(nanos: Long) = engine.use(null) { Native.engineTerrain(it, nanos) }?.let(OffRoadPacket::ground)
    override fun zeroTilt(nanos: Long) = engine.use(false) { Native.engineTiltZero(it, nanos) }
    override fun goBack(on: Boolean) = engine.use(Unit) { Native.engineWayBack(it, on) }
    override fun newWay() = engine.use(Unit) { Native.engineNewWay(it) }
    override fun kept() = engine.use(null) { Native.engineOffRoadKept(it) }
}
