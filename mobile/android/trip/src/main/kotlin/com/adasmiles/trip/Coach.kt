package com.adasmiles.trip

import com.adasmiles.contracts.*
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Judges a trip with four plain questions: enough distance, smooth, within the limits, economical? A question without
 * enough data stays open, and a trip that is too short gets no score at all.
 */
object Coach {
    private const val MIN_KM = 3.0
    private const val MIN_MINUTES = 5.0
    private const val MIN_COVERAGE = 0.7
    /** Seconds of following, or of a known limit, before they say something. */
    private const val MIN_SECONDS = 120.0

    fun score(t: TripTotals): DriveScore? {
        val km = t.distanceM / 1000
        if (km < MIN_KM || t.drivingS < MIN_MINUTES * 60 || t.coverage < MIN_COVERAGE) return null

        val distance = if (t.followingS < MIN_SECONDS) null else falling(t.closeFollowingS / t.followingS, 0.01, 0.35)
        // On a short trip one event may be bad luck: it is judged as if the trip had 10 km.
        val events = (t.hardBrakes + 0.7 * t.hardStarts + 0.7 * t.hardCorners) / max(km, 10.0) * 100
        val smooth = falling(events, 2.0, 60.0)
        val limits = if (t.limitKnownS < MIN_SECONDS) null else falling(t.speedingS / t.limitKnownS, 0.02, 0.40)
        // On thousands of real drives half of the drivers could have saved 0.5 % this way, one in twenty 5 % or more.
        val economy = if (t.energy <= 0) null else falling(wasted(t), 0.005, 0.15)

        val parts = listOf(distance to 0.35, smooth to 0.25, limits to 0.25, economy to 0.15).mapNotNull { (value, weight) -> value?.let { it to weight } }
        // Two answers are the least for a fair overall picture.
        if (parts.size < 2) return null
        val total = parts.sumOf { it.first * it.second } / parts.sumOf { it.second }
        fun shown(x: Double?) = x?.roundToInt() ?: DriveScore.UNKNOWN
        return DriveScore(total.roundToInt(), shown(distance), shown(smooth), shown(limits), shown(economy))
    }

    /**
     * At most three tips, the most useful first; safety comes before money. [Tip.value] means:
     * KEEP_DISTANCE share of the following time that was too close in percent; BRAKE_EARLIER, START_GENTLY and
     * SLOW_IN_CORNERS number of events; WATCH_LIMIT minutes above the limit; LOWER_TOP_SPEED top speed in m/s;
     * SWITCH_OFF_ENGINE minutes of standing; WELL_DONE the score. [Tip.saving] is money per 100 km.
     */
    fun tips(trip: TripRecord, car: CarProfile, earlier: List<TripRecord>): List<Tip> {
        val t = trip.totals
        val score = score(t) ?: return emptyList()
        val before = earlier.filter { it.carId == trip.carId && it.id != trip.id && !it.demo && it.startMillis < trip.startMillis }
            .sortedByDescending { it.startMillis }.take(10).map { it.totals }

        fun money(kind: TipKind) = t.avoidable[kind]?.let { it * car.pricePerUnit / (t.distanceM / 100_000) }?.takeIf { it.isFinite() && it >= MIN_SAVING }
        /** Once is chance, a habit is worth a word: often on this trip, or again and again on the last ones. */
        fun habit(count: (TripTotals) -> Int) = count(t) >= 3 || (count(t) >= 1 && before.count { count(it) >= 1 } >= max(2, before.size / 2))

        val found = buildList {
            if (score.distance in 0 until 70) add(Tip(TipKind.KEEP_DISTANCE, t.closeFollowingS / t.followingS * 100) to 300.0 - score.distance)
            if (score.limits in 0 until 70) add(Tip(TipKind.WATCH_LIMIT, t.speedingS / 60) to 280.0 - score.limits)
            if (habit { it.hardCorners }) add(Tip(TipKind.SLOW_IN_CORNERS, t.hardCorners.toDouble()) to 120.0 + 10 * min(t.hardCorners, 8))
            val braking = money(TipKind.BRAKE_EARLIER)
            if (habit { it.hardBrakes } || (braking ?: 0.0) >= WORTH_SAYING) add(Tip(TipKind.BRAKE_EARLIER, t.hardBrakes.toDouble(), braking) to 100.0 + 15 * min(t.hardBrakes, 8) + 50 * (braking ?: 0.0))
            val starting = money(TipKind.START_GENTLY)
            if (habit { it.hardStarts } || (starting ?: 0.0) >= WORTH_SAYING) add(Tip(TipKind.START_GENTLY, t.hardStarts.toDouble(), starting) to 60.0 + 10 * min(t.hardStarts, 8) + 50 * (starting ?: 0.0))
            money(TipKind.LOWER_TOP_SPEED)?.takeIf { it >= WORTH_SAYING }?.let { add(Tip(TipKind.LOWER_TOP_SPEED, t.maxSpeed, it) to 50 + 50 * it) }
            money(TipKind.SWITCH_OFF_ENGINE)?.takeIf { it >= WORTH_SAYING && !car.energy.isElectric && car.energy != Energy.HYBRID }
                ?.let { add(Tip(TipKind.SWITCH_OFF_ENGINE, t.standingS / 60, it) to 50 + 50 * it) }
        }.sortedByDescending { it.second }.map { it.first }.take(MAX_TIPS)

        val usual = before.mapNotNull { score(it)?.total }.takeIf { it.size >= 3 }?.average()
        // Praise only for something that was really judged, or for a clear improvement.
        val known = listOf(score.distance, score.smooth, score.limits, score.economy).count { it != DriveScore.UNKNOWN }
        val praise = (score.total >= 90 && known >= 3) || (usual != null && score.total >= 70 && score.total >= usual + 5)
        return if (praise) listOf(Tip(TipKind.WELL_DONE, score.total.toDouble())) + found.take(1) else found
    }

    /** Share of the energy a calmer drive would not have needed. */
    private fun wasted(t: TripTotals) = (t.avoidable.values.sum() / t.energy).coerceIn(0.0, 1.0)

    /** 100 up to [good], 0 from [bad] on, straight in between. */
    private fun falling(x: Double, good: Double, bad: Double) = (100 * (bad - x) / (bad - good)).coerceIn(0.0, 100.0)

    /** Per 100 km in the currency of the driver: less is not worth a number, and not worth a tip on its own. */
    private const val MIN_SAVING = 0.05
    private const val WORTH_SAYING = 0.25
    private const val MAX_TIPS = 3
}
