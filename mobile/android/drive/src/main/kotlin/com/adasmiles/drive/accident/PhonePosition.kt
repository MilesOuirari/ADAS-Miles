package com.adasmiles.drive.accident

import android.content.Context
import com.adasmiles.contracts.Reading
import com.adasmiles.drive.sensors.Fix
import com.adasmiles.drive.sensors.GpsFeed
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.withTimeoutOrNull

internal class Position(val lat: Double, val lon: Double)

/** Where the phone is; null if it cannot be found out now. */
internal fun interface PositionFinder { suspend fun find(): Position? }

/** Asks the running drive, otherwise the receiver of the phone. Without the permission there is no position. */
internal class PhonePosition(private val context: Context, private val reading: () -> Reading?) : PositionFinder {
    override suspend fun find(): Position? {
        val r = reading()?.takeUnless { it.demo }
        val lat = r?.latitude
        val lon = r?.longitude
        if (lat != null && lon != null) return Position(lat, lon)
        val best = MutableStateFlow<Fix?>(null)
        val gps = GpsFeed(context) { new -> best.update { better(it, new) } }
        if (!gps.start()) return null
        return try {
            (withTimeoutOrNull(LIMIT_MS) { best.first { it != null && it.accuracy <= GOOD_M } } ?: best.value)?.let { Position(it.lat, it.lon) }
        } finally { gps.stop() }
    }

    internal companion object {
        /** After this time the best position so far has to do. */
        const val LIMIT_MS = 30_000L
        /** Good enough to find the place, in metres. */
        const val GOOD_M = 15f

        /** The accuracy may be unknown (NaN). */
        fun better(old: Fix?, new: Fix): Fix = if (old == null || old.accuracy.isNaN() || new.accuracy <= old.accuracy) new else old
    }
}
