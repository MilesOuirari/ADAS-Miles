package com.adasmiles.drive.offroad

import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.OffRoadPacket
import com.adasmiles.contracts.OffRoadPacket.Slam
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.RecorderState
import com.adasmiles.contracts.WayBack
import com.adasmiles.drive.sensors.Fix
import com.adasmiles.trip.Sky

/** Joins what the core found out from camera and motion sensors with what GPS says. Belongs to the thread of the drive. */
internal class OffRoadMix {
    private var knowsCourse = false
    private var sunset: Long? = null
    private var sunsetAt = -1e9

    /** `core` null = it has nothing to say yet. `shaking` as in SensorHub. `oldZero`: that of an earlier drive, not confirmed yet. */
    fun mix(now: Double, millis: Long, core: OffRoadPacket.Moment?, r: Reading?, fix: Fix?, shaking: Float?, oldZero: Boolean, recorder: RecorderState): OffRoad {
        val fresh = fix?.takeIf { now - it.nanos * 1e-9 in -1.0..FRESH_S }
        val gps = fresh?.takeIf { it.accuracy <= GOOD_M }
        // The core records with it all the same, with a lot of room around the line. FixFilter has left out the useless ones.
        val rough = fresh
        // The course of an old fix stays true in a car that stands, and the core carries it on.
        knowsCourse = knowsCourse || gps?.heading?.isFinite() == true
        if (now - sunsetAt >= SUN_S) {
            val lat = core?.latitude ?: fix?.lat
            val lon = core?.longitude ?: fix?.lon
            if (lat != null && lon != null) { sunset = Sky.sunset(millis, lat, lon); sunsetAt = now }
        }
        val slam = core?.slam ?: Slam.OFF
        val standing = core?.standing == true || (gps != null && gps.speed < STILL && (shaking ?: 1f) < CALM)
        return OffRoad(
            side = core?.side, nose = core?.nose, zeroed = core?.zeroed == true, zeroOld = core?.zeroed == true && oldZero, canZero = core?.side != null && standing,
            place = when {
                gps != null -> PlaceSource.GPS
                rough != null && slam != Slam.TRACKING && slam != Slam.COASTING -> PlaceSource.ROUGH
                else -> when (slam) {
                    Slam.OFF -> PlaceSource.NONE
                    Slam.STARTING -> PlaceSource.STARTING
                    Slam.TRACKING -> PlaceSource.ESTIMATED
                    Slam.COASTING -> PlaceSource.COASTING
                    Slam.LOST -> PlaceSource.LOST
                }
            },
            placeSigma = if (gps != null) minOf(gps.accuracy, core?.placeSigma ?: gps.accuracy) else core?.placeSigma ?: rough?.accuracy?.takeIf { it.isFinite() } ?: core?.way?.sigma,
            // Where the core works it knows best, also that nobody knows: the other estimate is a number even in a car that never moved.
            heading = if (core != null) core.heading else r?.heading?.takeIf { knowsCourse }?.let { ((Math.toDegrees(it.toDouble()) + 360) % 360).toFloat() },
            // Without GPS the other estimate knows the speed from the accelerometer alone, and that runs away on bad ground.
            speed = if (gps == null && slam == Slam.TRACKING) core?.speed ?: r?.speed else r?.speed,
            altitude = core?.altitude ?: r?.altitude, climbed = core?.climbed,
            sunset = sunset, way = core?.way ?: WayBack(),
            recorder = recorder, sees = core?.sees == true,
        )
    }

    private companion object {
        const val FRESH_S = 3.0
        const val GOOD_M = 15f
        const val STILL = 0.3f
        const val CALM = 0.3f
        const val SUN_S = 60.0
    }
}
