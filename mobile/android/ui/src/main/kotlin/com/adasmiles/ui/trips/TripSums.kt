package com.adasmiles.ui.trips

import androidx.compose.runtime.Immutable
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.ui.Format
import java.time.YearMonth

/** Sum of some trips. The demo never counts. */
@Immutable
data class TripSum(val trips: Int, val metres: Double, val seconds: Double, val cost: Double, val energy: Double) {
    /** Only over a distance that says something. */
    val per100Km get() = if (metres > 2000 && energy > 0) energy / metres * 100_000 else null

    companion object {
        fun of(trips: List<TripRecord>): TripSum = trips.filter { !it.demo }.map { it.totals }.let { t ->
            TripSum(t.size, t.sumOf { it.distanceM }, t.sumOf { it.drivingS + it.standingS }, t.sumOf { it.cost }, t.sumOf { it.energy })
        }
    }
}

@Immutable
data class TripMonth(val month: YearMonth, val sum: TripSum, val trips: List<TripRecord>)

/** Which trips the list shows. */
@Immutable
data class TripFilter(val purpose: TripPurpose? = null, val carId: Long? = null) {
    fun matches(t: TripRecord) = (purpose == null || t.purpose == purpose) && (carId == null || t.carId == carId)
}

/** Newest first. A trip belongs to the month in which it began, at the place where it began. */
fun monthsOf(trips: List<TripRecord>, filter: TripFilter = TripFilter()): List<TripMonth> =
    trips.filter(filter::matches).sortedByDescending { it.startMillis }.groupBy { YearMonth.from(Format.at(it.startMillis, it.zoneId)) }
        .map { (month, list) -> TripMonth(month, TripSum.of(list), list) }.sortedByDescending { it.month }
