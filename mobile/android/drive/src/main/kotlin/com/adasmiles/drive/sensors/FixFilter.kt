package com.adasmiles.drive.sensors

/** One GPS position in SI units; NaN = missing. */
internal data class Fix(
    val nanos: Long, val lat: Double, val lon: Double, val altitude: Float, val speed: Float,
    /** Radians clockwise from north. */
    val heading: Float,
    val accuracy: Float, val speedAccuracy: Float,
)

/** What the system delivers, before any check. Angles in degrees; null = missing. */
internal data class RawFix(
    val nanos: Long, val lat: Double, val lon: Double,
    val altitude: Double? = null, val speed: Float? = null, val bearing: Float? = null,
    val accuracy: Float? = null, val speedAccuracy: Float? = null, val bearingAccuracy: Float? = null,
    /** From the satellite receiver itself, not mixed by the system from other sources. */
    val satellite: Boolean = true,
    /** Set by a test app, not measured. */
    val mock: Boolean = false,
)

/**
 * Lets only positions through that are fresh, in order and measured. The mixed provider of
 * Android 12+ helps out when the receiver itself is silent, never beside it: two sources
 * that disagree by some metres would look like sudden movement.
 */
internal class FixFilter(private val allowMock: Boolean) {
    private var last = Long.MIN_VALUE
    private var lastSatellite = Long.MIN_VALUE / 2

    fun accept(f: RawFix, nowNanos: Long): Fix? {
        if (f.mock && !allowMock) return null
        if (!f.lat.isFinite() || !f.lon.isFinite() || f.lat !in -90.0..90.0 || f.lon !in -180.0..180.0) return null
        if (f.lat == 0.0 && f.lon == 0.0) return null
        val age = nowNanos - f.nanos
        if (age > MAX_AGE || age < -MAX_AHEAD || f.nanos <= last) return null
        val accuracy = f.accuracy?.takeIf { it.isFinite() && it > 0 } ?: Float.NaN
        if (accuracy > MAX_ERROR_M) return null
        if (f.satellite) lastSatellite = f.nanos
        else if (f.nanos - lastSatellite < SATELLITE_SILENCE) return null
        last = f.nanos

        val speed = f.speed?.takeIf { it.isFinite() && it in 0f..120f }
        // The direction of a standing car is noise.
        val heading = f.bearing?.takeIf {
            it.isFinite() && speed != null && speed > MIN_HEADING_SPEED && (f.bearingAccuracy ?: 0f) < MAX_HEADING_ERROR
        }
        return Fix(
            f.nanos, f.lat, f.lon,
            f.altitude?.toFloat()?.takeIf { it.isFinite() } ?: Float.NaN,
            speed ?: Float.NaN,
            heading?.let { Math.toRadians(it.toDouble()).toFloat() } ?: Float.NaN,
            accuracy,
            f.speedAccuracy?.takeIf { it.isFinite() && it > 0 && speed != null } ?: Float.NaN,
        )
    }

    private companion object {
        const val MAX_AGE = 4_000_000_000L
        const val MAX_AHEAD = 100_000_000L
        const val SATELLITE_SILENCE = 2_500_000_000L
        const val MAX_ERROR_M = 100f
        const val MIN_HEADING_SPEED = 2f
        const val MAX_HEADING_ERROR = 25f
    }
}

/** Turning rate from two GPS directions, for phones without gyroscope. */
internal class YawFromGps {
    private var nanos = 0L
    private var heading = Float.NaN

    /** Radians per second, clockwise; 0 if unknown. */
    fun update(f: Fix): Float {
        val dt = (f.nanos - nanos) * 1e-9
        val before = heading
        nanos = f.nanos
        heading = f.heading
        if (before.isNaN() || f.heading.isNaN() || dt !in 0.2..3.0) return 0f
        val turn = Math.IEEEremainder((f.heading - before).toDouble(), 2 * Math.PI)
        return (turn / dt).toFloat().coerceIn(-1f, 1f)
    }
}
