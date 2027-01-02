package com.adasmiles.drive.sensors

import kotlin.math.abs
import kotlin.math.sqrt

/**
 * Joins accelerometer and gyroscope, which report separately, to one sample per
 * accelerometer event and turns it to the axes of the camera picture.
 */
internal class ImuMerger(
    private val turn: MountTurn,
    private val hasGyroscope: Boolean,
    private val out: (nanos: Long, accel: FloatArray, gyro: FloatArray) -> Unit,
) {
    private val gyro = FloatArray(3)
    private var gyroAt = 0L
    private val a = FloatArray(3)
    private val g = FloatArray(3)
    /** Turning rate worked out from GPS for phones without gyroscope, clockwise from above. */
    @Volatile var substituteYaw = 0f

    fun gyroscope(nanos: Long, x: Float, y: Float, z: Float) {
        gyro[0] = x; gyro[1] = y; gyro[2] = z
        gyroAt = nanos
    }

    /** Returns true when the phone was turned in its holder. */
    fun accelerometer(nanos: Long, x: Float, y: Float, z: Float): Boolean {
        val turned = turn.update(nanos * 1e-9, x, y, z)
        MountAxes.toCamera(x, y, z, turn.degrees, a)
        if (!hasGyroscope) {
            g[0] = 0f; g[1] = 0f; g[2] = substituteYaw
        } else {
            // A sample without a fresh turning rate would pretend that the car drives straight on.
            if (gyroAt == 0L || abs(nanos - gyroAt) > MAX_GYRO_AGE) return turned
            MountAxes.toCamera(gyro[0], gyro[1], gyro[2], turn.degrees, g)
        }
        out(nanos, a, g)
        return turned
    }

    private companion object { const val MAX_GYRO_AGE = 100_000_000L }
}

/** Lets about 100 samples per second through, however fast and uneven they come. */
internal class Thinner {
    private var last = Long.MIN_VALUE / 2

    fun take(nanos: Long): Boolean {
        // An earlier time: the clock of the sensor began again.
        if (nanos >= last && nanos - last < GAP) return false
        last = nanos
        return true
    }

    /** Less than 10 ms, because nothing comes exactly in time: sensors with 100 per second lose nothing. */
    private companion object { const val GAP = 7_000_000L }
}

/** Shaking of the phone: tells a car with running engine from a parked one while GPS is silent. */
internal class ShakeMeter {
    private var mean = 9.81f
    private var variance = 0f
    /** Standard deviation of the acceleration during about the last two seconds [m/s²]. */
    val level: Float get() = sqrt(variance)

    fun add(x: Float, y: Float, z: Float) {
        val size = sqrt(x * x + y * y + z * z)
        val d = size - mean
        mean += d * SHARE
        variance += (d * d - variance) * SHARE
    }

    private companion object { const val SHARE = 0.005f }
}
