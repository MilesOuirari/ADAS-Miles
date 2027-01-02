package com.adasmiles.app

import android.app.Application
import android.hardware.Sensor
import android.hardware.SensorManager
import android.location.Location
import android.location.LocationManager
import android.os.SystemClock
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin
import org.robolectric.Shadows.shadowOf
import org.robolectric.shadows.SensorEventBuilder
import org.robolectric.shadows.ShadowSensor

/**
 * A drive that never happened, with the GPS and the motion sensors that belong to it. The phone stands upright in its holder and looks
 * straight ahead. Metres to the north and east of the start, angles in degrees, clockwise.
 */
internal class MadeUpDrive(phone: Application) {
    private val gps = shadowOf(phone.getSystemService(LocationManager::class.java))
    private val sensors = shadowOf(phone.getSystemService(SensorManager::class.java))
    private val accelerometer = ShadowSensor.newInstance(Sensor.TYPE_ACCELEROMETER).also(sensors::addSensor)
    private val gyroscope = ShadowSensor.newInstance(Sensor.TYPE_GYROSCOPE).also(sensors::addSensor)

    var north = 0.0; private set
    var east = 0.0; private set
    var heading = 20.0; private set
    var speed = 0.0; private set
    /** To the right. */
    var lean = 0.0; private set
    val fromStart get() = hypot(north, east)
    private val track = mutableListOf(0.0 to 0.0)
    private var ticks = 0
    private var last = SystemClock.elapsedRealtimeNanos()

    /** The next twentieth of a second; the clock of the phone has gone on already. [turn]: degrees per second. */
    fun step(speedWanted: Double, turn: Double, leanWanted: Double = 0.0) {
        val push = ((speedWanted - speed) / DT).coerceIn(-2.0, 2.0)
        val roll = ((leanWanted - lean) / DT).coerceIn(-8.0, 8.0)
        val now = SystemClock.elapsedRealtimeNanos()
        for (k in 1..SAMPLES) {
            val dt = DT / SAMPLES
            speed += push * dt; lean += roll * dt; heading += turn * dt
            north += speed * cos(rad(heading)) * dt
            east += speed * sin(rad(heading)) * dt
            val t = last + (now - last) * k / SAMPLES
            // Forward, right, down; what a phone at rest measures points up.
            val aside = speed * rad(turn)
            feel(accelerometer, t, push, aside * cos(rad(lean)) - G * sin(rad(lean)), -G * cos(rad(lean)) - aside * sin(rad(lean)))
            feel(gyroscope, t, rad(roll), rad(turn) * sin(rad(lean)), rad(turn) * cos(rad(lean)))
        }
        last = now
        if (ticks++ % 20 == 0) fix()
        if (track.last().let { (n, e) -> hypot(north - n, east - e) } > 1) track += north to east
    }

    /** How to steer so that the car comes back onto its own track and follows it home. */
    fun homeward(way: List<Pair<Double, Double>>): Double {
        val here = way.indices.minBy { hypot(way[it].first - north, way[it].second - east) }
        val (n, e) = way[(here - AHEAD).coerceAtLeast(0)]
        var off = Math.toDegrees(atan2(e - east, n - north)) - heading
        while (off > 180) off -= 360
        while (off < -180) off += 360
        return (off * 1.2).coerceIn(-35.0, 35.0)
    }

    fun track() = track.toList()

    private fun feel(sensor: Sensor, nanos: Long, forward: Double, right: Double, down: Double) = sensors.sendSensorEventToListeners(
        SensorEventBuilder.newBuilder().setSensor(sensor).setTimestamp(nanos).setValues(floatArrayOf(right.toFloat(), -down.toFloat(), -forward.toFloat())).build(),
    )

    /** One to two metres wrong, slowly changing, as under an open sky. */
    private fun fix() = gps.simulateLocation(Location(LocationManager.GPS_PROVIDER).apply {
        val s = ticks / 20.0
        latitude = 50.7 + (north + 1.2 * sin(s / 17)) / 111_195.0
        longitude = 7.1 + (east + 1.2 * cos(s / 23)) / (111_195.0 * cos(rad(50.7)))
        altitude = 312.0
        speed = this@MadeUpDrive.speed.toFloat(); speedAccuracyMetersPerSecond = 0.3f
        accuracy = 4f; verticalAccuracyMeters = 5f
        // A receiver that stands knows no direction.
        if (this@MadeUpDrive.speed > 0.5) { bearing = Math.floorMod(heading.toInt(), 360).toFloat(); bearingAccuracyDegrees = 3f }
        time = System.currentTimeMillis(); elapsedRealtimeNanos = last
    })

    private companion object {
        const val DT = 0.05
        /** 100 per second. */
        const val SAMPLES = 5
        const val G = 9.81
        /** Points of the track, one metre apart. */
        const val AHEAD = 7
        fun rad(degrees: Double) = Math.toRadians(degrees)
    }
}
