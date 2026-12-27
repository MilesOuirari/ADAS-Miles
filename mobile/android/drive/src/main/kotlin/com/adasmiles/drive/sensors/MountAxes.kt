package com.adasmiles.drive.sensors

import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.exp
import kotlin.math.hypot
import kotlin.math.roundToInt

/**
 * How the phone sits in its holder, as the angle Android uses for the display:
 * 0 = natural position, 90 = turned to the left (its top points left), 180, 270.
 */
internal object MountAxes {
    /**
     * Turns a sensor vector from the phone's axes (x right, y up, z out of the screen)
     * into the axes of the upright picture of the back camera: x forward, y right, z down.
     */
    fun toCamera(x: Float, y: Float, z: Float, turn: Int, out: FloatArray) {
        out[0] = -z
        when (turn) {
            90 -> { out[1] = -y; out[2] = -x }
            180 -> { out[1] = -x; out[2] = y }
            270 -> { out[1] = y; out[2] = x }
            else -> { out[1] = x; out[2] = -y }
        }
    }

    /** Clockwise degrees that turn a buffer of the back camera upright. */
    fun bufferRotation(sensorOrientation: Int, turn: Int) = Math.floorMod(sensorOrientation - turn, 360)
}

/**
 * Finds the position in the holder from gravity. The display rotation is only a first
 * guess: it is wrong while the screen is off, while rotation is locked and while another
 * app in front uses its own orientation.
 */
internal class MountTurn(initial: Int) {
    @Volatile var degrees = initial
        private set

    /** Smoothed, in phone axes; points up, because that is what a phone at rest measures. Changes with every sample. */
    val gravity = FloatArray(3)
    private var began = 0.0
    private var last = 0.0
    private var other = 0
    private var otherSince = 0.0
    private var settled = false

    /** Accelerometer sample in phone axes. Returns true when the position changed. */
    fun update(seconds: Double, ax: Float, ay: Float, az: Float): Boolean {
        if (last == 0.0) {
            began = seconds; gravity[0] = ax; gravity[1] = ay; gravity[2] = az
        }
        val keep = exp(-(seconds - last).coerceIn(0.0, 1.0) / SMOOTHING_S).toFloat()
        gravity[0] += (ax - gravity[0]) * (1 - keep)
        gravity[1] += (ay - gravity[1]) * (1 - keep)
        gravity[2] += (az - gravity[2]) * (1 - keep)
        last = seconds
        if (seconds - began < FIRST_LOOK_S) return false

        // Lying flat says nothing about the holder.
        if (hypot(gravity[0], gravity[1]) < MIN_IN_PLANE) { other = degrees; return false }
        val angle = Math.toDegrees(atan2(gravity[0], gravity[1]).toDouble())
        val nearest = Math.floorMod((angle / 90).roundToInt() * 90, 360)
        val off = abs(Math.floorMod((angle - degrees).roundToInt() + 180, 360) - 180)
        if (nearest == degrees || (settled && off < SWITCH_ANGLE)) {
            settled = settled || nearest == degrees
            other = degrees
            return false
        }
        if (nearest != other) { other = nearest; otherSince = seconds }
        if (settled && seconds - otherSince < SWITCH_S) return false
        degrees = nearest
        settled = true
        return true
    }

    private companion object {
        const val SMOOTHING_S = 0.4
        const val FIRST_LOOK_S = 0.3
        const val MIN_IN_PLANE = 5f
        /** Well beyond 45 degrees, so bends and braking never look like a turned phone. */
        const val SWITCH_ANGLE = 60
        const val SWITCH_S = 1.5
    }
}
