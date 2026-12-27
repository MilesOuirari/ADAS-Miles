package com.adasmiles.ui.trips

import com.adasmiles.contracts.TripPoint
import com.adasmiles.ui.Replay
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot

/** Shape of a trip without a map: metres east and south of its first point. */
class RouteTrack(val points: List<Point>) {
    data class Point(val x: Float, val y: Float, val seconds: Float, val speed: Float, val use: Float?)

    val width: Float
    val height: Float
    val left: Float
    val top: Float

    init {
        left = points.minOf { it.x }
        top = points.minOf { it.y }
        width = points.maxOf { it.x } - left
        height = points.maxOf { it.y } - top
    }

    /** Place of the car at that second. */
    fun at(seconds: Float): Point = points.minBy { abs(it.seconds - seconds) }

    companion object {
        /** Places in a recording come from GPS and shake while the car stands. */
        private const val STEP_M = 4f
        /** Below this size there is no shape to look at. */
        private const val MIN_M = 60f

        /** Null if the recording has no places, for example because the driver did not want them. */
        fun of(replay: Replay, trip: List<TripPoint>, samples: Int = 500): RouteTrack? {
            if (!replay.length.isFinite() || replay.length <= 0) return null
            val found = ArrayList<Point>()
            var lat0 = 0.0
            var lon0 = 0.0
            for (i in 0..samples) {
                val s = replay.length * i / samples
                val r = replay.reading(s) ?: continue
                val lat = r.latitude?.takeIf { it.isFinite() } ?: continue
                val lon = r.longitude?.takeIf { it.isFinite() } ?: continue
                if (!r.gpsOk || (lat == 0.0 && lon == 0.0)) continue
                if (found.isEmpty()) { lat0 = lat; lon0 = lon }
                val x = ((lon - lon0) * METRES_PER_DEGREE * cos(lat0 * PI / 180)).toFloat()
                val y = (-(lat - lat0) * METRES_PER_DEGREE).toFloat()
                val before = found.lastOrNull()
                if (before != null && hypot(x - before.x, y - before.y) < STEP_M) continue
                val bin = trip.firstOrNull { it.t >= s }
                found += Point(x, y, s.toFloat(), r.speed?.takeIf { it.isFinite() } ?: bin?.speed ?: 0f, bin?.energyPer100Km)
            }
            if (found.size < 3) return null
            return RouteTrack(found).takeIf { maxOf(it.width, it.height) >= MIN_M }
        }

        private const val METRES_PER_DEGREE = 111_195.0
    }
}
