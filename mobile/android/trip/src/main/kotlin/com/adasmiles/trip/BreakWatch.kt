package com.adasmiles.trip

import com.adasmiles.contracts.TripRecord

/**
 * Reminds of a break: after two hours at the wheel, late at night after one and a half, then every half hour until
 * the driver rests. It counts time, it does not see whether somebody is tired.
 *
 * Standing in a jam is no rest, so only [REST_S] without moving starts the count again.
 */
class BreakWatch(carriedS: Double = 0.0) {
    /** At the wheel since the last rest. */
    var atWheelS = carriedS; private set
    private var standingS = 0.0
    private var remindedAt = Double.NEGATIVE_INFINITY

    /** Call about once per second. `moving` null = speed unknown. Returns true at the moment of a reminder. */
    fun update(dtS: Double, moving: Boolean?, hour: Int): Boolean {
        if (!(dtS > 0)) return false
        atWheelS += dtS
        standingS = if (moving == false) standingS + dtS else 0.0
        if (standingS >= REST_S) { atWheelS = 0.0; remindedAt = Double.NEGATIVE_INFINITY; return false }
        // Not while standing: at a red light it only disturbs, and whoever rests has understood it.
        if (moving != true || atWheelS < limitS(hour) || atWheelS - remindedAt < AGAIN_S) return false
        remindedAt = atWheelS
        return true
    }

    companion object {
        const val REST_S = 15 * 60.0
        private const val AGAIN_S = 30 * 60.0

        fun limitS(hour: Int) = if (hour >= 23 || hour < 6) 1.5 * 3600 else 2.0 * 3600

        /** What earlier trips add: several short ones without a rest in between are one long one. */
        fun carried(trips: List<TripRecord>, startMillis: Long): Double {
            var next = startMillis
            var sum = 0.0
            for (t in trips.filter { !it.demo && it.endMillis <= startMillis }.sortedByDescending { it.endMillis }) {
                val pause = (next - t.endMillis) / 1000.0
                if (pause >= REST_S) break
                // The clock was changed, or two phones wrote: count nothing twice.
                if (t.startMillis > t.endMillis || pause < 0) break
                sum += pause + (t.endMillis - t.startMillis) / 1000.0
                next = t.startMillis
            }
            return sum
        }
    }
}
