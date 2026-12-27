package com.adasmiles.trip

import com.adasmiles.contracts.*
import java.time.DateTimeException
import java.time.Instant
import java.time.YearMonth
import java.time.ZoneId
import java.time.ZoneOffset
import kotlin.math.abs
import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.max
import kotlin.math.min

/** Compares what was filled up with what the model expected and derives the factor of the car. */
object FuelLearning {

    /** Everything between two times the tank was filled to the top. */
    data class Interval(
        val fromMillis: Long, val toMillis: Long, val amount: Double,
        /** From the odometer; null if it was not entered. */
        val drivenKm: Double?,
        val recordedKm: Double,
        /** Real use divided by the model with factor 1, corrected for kilometres that were not recorded. */
        val factor: Double?,
        /** Share of the driven distance that was recorded, 0..1; null without odometer. */
        val coverage: Double?,
    ) {
        /** Real use, only with odometer. */
        val per100Km get() = drivenKm?.let { amount / it * 100 }
    }

    /**
     * New factor from all full-to-full intervals, newest first in weight. Without a usable interval the factor stays,
     * and without any interval it is 1: a wrong fill-up that is deleted leaves no trace.
     */
    fun learn(car: CarProfile, fillUps: List<FillUp>, trips: List<TripRecord>): Double {
        val all = intervals(car, fillUps, trips)
        if (all.isEmpty()) return 1.0
        val usable = all.filter { it.usable }.takeLast(MAX_INTERVALS)
        if (usable.isEmpty()) return EnergyModel.learned(car)
        val logs = usable.map { ln(it.factor!!) }
        val middle = median(logs)
        val spread = max(1.4826 * median(logs.map { abs(it - middle) }), MIN_SPREAD)

        var sum = 0.0
        var weights = PRIOR_KM
        usable.forEachIndexed { i, interval ->
            // One wrong entry spoils the interval before and the one after it: both lie far off, in opposite directions.
            if (usable.size >= 3 && abs(logs[i] - middle) > 2.5 * spread) return@forEachIndexed
            val age = usable.size - 1 - i
            val trust = if (interval.coverage == null) 0.5 else interval.coverage
            val weight = min(interval.recordedKm, MAX_KM) * trust * FORGETTING.pow(age)
            sum += weight * logs[i]
            weights += weight
        }
        return exp(sum / weights).coerceIn(EnergyModel.FACTORS)
    }

    /** All full-to-full intervals of the car, oldest first. */
    fun intervals(car: CarProfile, fillUps: List<FillUp>, trips: List<TripRecord>): List<Interval> {
        val own = fillUps.filter { it.carId == car.id && it.amount.isFinite() && it.amount > 0 }.sortedBy { it.timeMillis }
        val driven = trips.filter { it.carId == car.id && !it.demo && it.endMillis > it.startMillis }
        val full = own.filter { it.full }
        return full.zipWithNext().map { (a, b) ->
            val amount = own.filter { it.timeMillis > a.timeMillis && it.timeMillis <= b.timeMillis }.sumOf { it.amount }
            var recorded = 0.0
            var expected = 0.0
            for (t in driven) {
                val share = overlap(t, a.timeMillis, b.timeMillis)
                if (share <= 0) continue
                recorded += t.totals.distanceM / 1000 * share
                expected += t.totals.energy / (t.totals.learnedFactor?.takeIf { it > 0 } ?: 1.0) * share
            }
            val start = a.odometerKm
            val end = b.odometerKm
            val km = if (start != null && end != null && end > start) end - start else null
            Interval(
                a.timeMillis, b.timeMillis, amount, km, recorded,
                factor = (if (expected > 0) amount / (expected * if (km != null && recorded > 0) max(km / recorded, 1.0) else 1.0) else null)?.takeIf { it.isFinite() && it > 0 },
                coverage = km?.let { min(1.0, recorded / it) },
            )
        }
    }

    private val Interval.usable: Boolean
        get() = factor != null && factor in PLAUSIBLE && recordedKm >= MIN_KM && (coverage == null || coverage >= MIN_COVERAGE) &&
            // Recorded far more than the odometer moved: one of the two readings is wrong.
            (drivenKm == null || recordedKm <= drivenKm * 1.15 + 5)

    /** Share of a trip between two moments: filling up may happen in the middle of a recording. */
    private fun overlap(t: TripRecord, from: Long, to: Long) =
        (min(t.endMillis, to) - max(t.startMillis, from)).coerceAtLeast(0) / (t.endMillis - t.startMillis).toDouble()

    private fun Double.pow(n: Int): Double { var x = 1.0; repeat(n) { x *= this }; return x }

    internal fun median(x: List<Double>): Double = x.sorted().let { s -> if (s.isEmpty()) 0.0 else (s[(s.size - 1) / 2] + s[s.size / 2]) / 2 }

    private const val MIN_KM = 80.0
    /** Below, the missing kilometres may have been quite different from the recorded ones. */
    private const val MIN_COVERAGE = 0.6
    private const val MAX_INTERVALS = 10
    private const val MAX_KM = 1000.0
    private const val FORGETTING = 0.8
    /** The model itself counts like this many kilometres: one filling is uncertain by about 5 %, depending on the pump. */
    private const val PRIOR_KM = 100.0
    private const val MIN_SPREAD = 0.05
    /** Outside, an entry is wrong: a forgotten filling, a slipped decimal point. */
    private val PLAUSIBLE = 0.5..1.9
}

/** What driving has cost. Money is a plain number here; formatting it belongs to the screens. */
object Costs {
    data class Month(
        val month: YearMonth, val trips: Int, val distanceKm: Double,
        /** From the trips. */
        val energy: Double, val cost: Double, val co2Kg: Double,
        /** From the fill-ups of the month, 0 = none entered. */
        val paid: Double, val filled: Double,
    )

    /** Price per unit at [millis]: of the last fill-up before, else the first one after, else the one of the car. */
    fun priceAt(millis: Long, car: CarProfile, fillUps: List<FillUp>): Double {
        val priced = fillUps.filter { it.carId == car.id && it.pricePerUnit.isFinite() && it.pricePerUnit > 0 }
        return (priced.filter { it.timeMillis <= millis }.maxByOrNull { it.timeMillis } ?: priced.minByOrNull { it.timeMillis })?.pricePerUnit ?: car.pricePerUnit
    }

    /** Cost of the fuel or electricity of a trip with the price that was paid at that time. */
    fun ofTrip(trip: TripRecord, car: CarProfile, fillUps: List<FillUp>) = trip.totals.energy * priceAt(trip.startMillis, car, fillUps)

    /** Newest month first. A trip belongs to the month in which it began, where it began. */
    fun perMonth(car: CarProfile, trips: List<TripRecord>, fillUps: List<FillUp>, zone: ZoneId): List<Month> {
        fun month(millis: Long, z: ZoneId) = YearMonth.from(Instant.ofEpochMilli(millis).atZone(z))
        val byTrip = trips.filter { it.carId == car.id && !it.demo }.groupBy { t -> month(t.startMillis, try { ZoneId.of(t.zoneId) } catch (_: DateTimeException) { ZoneOffset.UTC }) }
        val byFill = fillUps.filter { it.carId == car.id }.groupBy { month(it.timeMillis, zone) }
        return (byTrip.keys + byFill.keys).sortedDescending().map { m ->
            val t = byTrip[m].orEmpty()
            val f = byFill[m].orEmpty()
            Month(
                m, t.size, t.sumOf { it.totals.distanceM } / 1000, t.sumOf { it.totals.energy }, t.sumOf { ofTrip(it, car, fillUps) }, t.sumOf { it.totals.co2Kg },
                paid = f.sumOf { it.amount * it.pricePerUnit }, filled = f.sumOf { it.amount },
            )
        }
    }
}
