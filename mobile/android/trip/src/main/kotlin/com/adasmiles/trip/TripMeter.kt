package com.adasmiles.trip

import com.adasmiles.contracts.*

/** One reading per call, 1 to 20 per second. Unknown speed or slope is allowed. */
class TripMeter(private val car: CarProfile) {
    fun add(r: Reading, wallMillis: Long) {}
    val totals: TripTotals get() = TripTotals()
    /** Smoothed present use per 100 km, or per hour below walking speed; null = unknown. */
    val energyNow: Double? get() = null
    /** Reduced to at most `max` points for diagrams. */
    fun points(max: Int = 600): List<TripPoint> = emptyList()
}
