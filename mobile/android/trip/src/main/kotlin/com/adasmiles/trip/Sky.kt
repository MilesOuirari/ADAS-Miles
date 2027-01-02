package com.adasmiles.trip

import java.time.Instant
import java.time.ZoneOffset
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.asin
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/** What place and time alone say about light and warmth. No network, no sensor. */
object Sky {
    /** Upper edge of the sun on the horizon, with refraction. */
    private const val HORIZON_DEG = -0.833

    fun isNight(millis: Long, latitude: Double, longitude: Double) = sunHeight(millis, latitude, longitude) < HORIZON_DEG

    /** Height of the sun above the horizon in degrees; formula of the Astronomical Almanac, good to about 0.02 degrees. */
    fun sunHeight(millis: Long, latitude: Double, longitude: Double): Double {
        val days = millis / 86_400_000.0 - 10_957.5   // since noon of 1 January 2000
        val anomaly = Math.toRadians(357.528 + 0.9856003 * days)
        val ecliptic = Math.toRadians(280.460 + 0.9856474 * days + 1.915 * sin(anomaly) + 0.020 * sin(2 * anomaly))
        val tilt = Math.toRadians(23.439 - 0.0000004 * days)
        val declination = asin(sin(tilt) * sin(ecliptic))
        val ascension = kotlin.math.atan2(cos(tilt) * sin(ecliptic), cos(ecliptic))
        val sidereal = Math.toRadians((18.697374558 + 24.06570982441908 * days) * 15 + longitude)
        val lat = Math.toRadians(latitude)
        return Math.toDegrees(asin(sin(lat) * sin(declination) + cos(lat) * cos(declination) * cos(sidereal - ascension)))
    }

    /** The next time the sun goes down, to a few seconds. Null if it does not within a day: midnight sun or polar night. */
    fun sunset(millis: Long, latitude: Double, longitude: Double): Long? {
        fun up(t: Long) = !isNight(t, latitude, longitude)
        var before = millis
        while (!(up(before) && !up(before + STEP_MS))) {
            before += STEP_MS
            if (before >= millis + 86_400_000) return null
        }
        var low = before
        var high = before + STEP_MS
        while (high - low > 1000) { val middle = (low + high) / 2; if (up(middle)) low = middle else high = middle }
        return high
    }

    private const val STEP_MS = 600_000L

    /**
     * Usual air temperature for the season, the hour and the latitude in °C. The phone cannot measure the air
     * outside; the season explains most of the extra use in winter. Anchored to the German mean of 1991-2020
     * (9.3 °C, January 0.9, July 18.3); a single day differs by about 5 degrees.
     */
    fun usualTemperature(millis: Long, latitude: Double = 51.0, longitude: Double = 10.0): Double {
        val utc = Instant.ofEpochMilli(millis).atOffset(ZoneOffset.UTC)
        val north = min(abs(latitude), 75.0)
        val season = utc.dayOfYear - 20 + if (latitude < 0) 182.6 else 0.0
        val solarHour = utc.hour + utc.minute / 60.0 + longitude / 15
        return 27 - 0.347 * north - 8.8 * min(1.0, north / 45) * cos(2 * PI * season / 365.25) +
            3.5 * cos(2 * PI * (solarHour - 15) / 24)
    }
}
