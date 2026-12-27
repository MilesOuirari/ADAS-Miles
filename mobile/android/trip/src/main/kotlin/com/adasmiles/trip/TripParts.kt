package com.adasmiles.trip

import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.TripPoint
import kotlin.math.abs
import kotlin.math.max

/**
 * Hard braking, starting and cornering. A single wild value does not count, and braking and starting must also
 * show in the speed: a phone that slips in its holder is not the driver's fault.
 */
internal class HardEvents {
    var brakes = 0; private set
    var starts = 0; private set
    var corners = 0; private set

    private inner class Event(val limit: Double, val done: () -> Unit) {
        var held = 0.0
        var quiet = PAUSE_S
        var speedBefore = 0.0

        fun add(strength: Double, speed: Double, previousSpeed: Double, dt: Double, visible: (Double) -> Boolean) {
            if (strength >= limit) {
                if (held == 0.0) speedBefore = previousSpeed
                held += dt
                if (held >= HOLD_S && quiet >= PAUSE_S && visible(speed - speedBefore)) { done(); quiet = 0.0 }
                else if (quiet < PAUSE_S) quiet = 0.0
            } else {
                if (strength < limit * 0.7) held = 0.0
                quiet += dt
            }
        }

        fun reset() { held = 0.0; quiet = PAUSE_S }
    }

    private val brake = Event(BRAKE) { brakes++ }
    private val start = Event(START) { starts++ }
    private val corner = Event(CORNER) { corners++ }
    /** Speed of the reading before; null after a gap. */
    private var previous: Double? = null

    fun add(r: Reading, speed: Double, dt: Double) {
        val along = r.acceleration.toDouble().takeIf { it.isFinite() && abs(it) < 15 } ?: 0.0
        val across = r.lateral.toDouble().takeIf { it.isFinite() && abs(it) < 15 } ?: 0.0
        val step = minOf(dt, 1.0)
        val before = previous ?: speed
        brake.add(-along, speed, before, step) { it <= -SEEN }
        start.add(along, speed, before, step) { it >= SEEN }
        corner.add(abs(across), speed, before, step) { speed > 3 }
        previous = speed
    }

    fun reset() { brake.reset(); start.reset(); corner.reset(); previous = null }

    private companion object {
        // m/s²: clearly more than everyday driving (about 1 to 2), well below an emergency stop (8)
        const val BRAKE = 3.5
        const val START = 3.0
        const val CORNER = 4.0
        const val HOLD_S = 0.4
        const val PAUSE_S = 3.0
        /** Change of speed (m/s) an event must cause. */
        const val SEEN = 0.8
    }
}

/**
 * Time behind another vehicle. A short time gap counts as too close only once it has lasted: a car that cuts in
 * is not the driver's fault.
 */
internal class FollowingMeter {
    var all = 0.0; private set
    var close = 0.0; private set
    private var lasting = 0.0

    fun add(r: Reading, speed: Double, dt: Double) {
        val gap = r.headway?.toDouble()
        if (gap == null || !gap.isFinite() || gap <= 0 || !r.leadReliable || speed < MIN_SPEED || dt > 2) { lasting = 0.0; return }
        if (gap > FAR_S) { lasting = 0.0; return }
        all += dt
        if (gap >= CLOSE_S) { lasting = 0.0; return }
        lasting += dt
        if (lasting > PATIENCE_S) close += dt
    }

    fun reset() { lasting = 0.0 }

    private companion object {
        /** Below 30 km/h queues are normal. */
        const val MIN_SPEED = 8.3
        /** Beyond this gap nobody is followed. */
        const val FAR_S = 5.0
        /** Close to half of the recommended distance ("half the speedometer" is 1.8 s). */
        const val CLOSE_S = 1.0
        const val PATIENCE_S = 3.0
    }
}

/** Distance on fast roads: more than 80 km/h for a longer time, or at once where a sign allows 120 or more. */
internal class MotorwayMeter {
    var metres = 0.0; private set
    private var waiting = 0.0
    private var seconds = 0.0

    fun add(limit: Limit, speed: Double, metres: Double, dt: Double) {
        if (speed < FAST) { reset(); return }
        seconds += dt
        waiting += metres
        if (seconds >= LONG_S || limit is Limit.None || (limit is Limit.Kmh && limit.value >= 120)) {
            this.metres += waiting
            waiting = 0.0
            seconds = max(seconds, LONG_S)
        }
    }

    fun reset() { waiting = 0.0; seconds = 0.0 }

    private companion object {
        const val FAST = 80 / 3.6
        /** Country roads rarely allow it for so long. */
        const val LONG_S = 180.0
    }
}

/** Metres climbed. Only rises of more than [DEAD_M] count, otherwise noise on a flat road would add up. */
internal class Climb {
    private var height = 0.0
    private var low = 0.0
    private var counted = 0.0
    val metres get() = counted

    fun add(rise: Double) {
        height += rise
        if (height < low) low = height
        if (height > low + DEAD_M) { counted += height - low - DEAD_M; low = height - DEAD_M }
    }

    private companion object { const val DEAD_M = 2.0 }
}

/** Course of the trip in bins of equal time. When there are too many, neighbours are joined, so memory stays small. */
internal class PointLog {
    private class Bin(var end: Double, var seconds: Double, var metres: Double, var total: Double, var energy: Double, var limit: Int, var altitude: Float?)

    private val bins = ArrayList<Bin>()
    private var width = 1.0
    private var total = 0.0

    fun begin(r: Reading) { if (bins.isEmpty()) bins += Bin(0.0, 0.0, 0.0, 0.0, 0.0, limitOf(r), altitudeOf(r)) }

    fun idle(end: Double, r: Reading) = add(end, 0.0, 0.0, 0.0, r)

    fun add(end: Double, metres: Double, seconds: Double, energy: Double, r: Reading) {
        total += metres
        val open = bins.lastOrNull()
        if (open != null && bins.size > 1 && open.seconds + seconds <= width + 1e-6) {
            open.end = end; open.seconds += seconds; open.metres += metres; open.total = total; open.energy += energy
            open.limit = limitOf(r); altitudeOf(r)?.let { open.altitude = it }
        } else bins += Bin(end, seconds, metres, total, energy, limitOf(r), altitudeOf(r))
        if (bins.size > MAX_BINS) { join(bins, 2).let { bins.clear(); bins += it }; width *= 2 }
    }

    fun reduced(max: Int): List<TripPoint> {
        if (max <= 0) return emptyList()
        val shown = if (bins.size <= max) bins else if (max == 1) listOf(bins.last()) else join(bins, (bins.size - 2) / (max - 1) + 1)
        return shown.map { b ->
            TripPoint(
                b.end.toFloat(), b.total.toFloat(), (if (b.seconds > 0) b.metres / b.seconds else 0.0).toFloat(),
                if (b.metres >= 3 * b.seconds && b.metres > 0) (b.energy / b.metres * 100_000).coerceIn(0.0, 99.9).toFloat() else null,
                b.limit, b.altitude,
            )
        }
    }

    /** The first bin is the start of the trip and stays. */
    private fun join(from: List<Bin>, n: Int): List<Bin> = listOf(from.first()) + from.drop(1).chunked(n).map { g ->
        Bin(g.last().end, g.sumOf { it.seconds }, g.sumOf { it.metres }, g.last().total, g.sumOf { it.energy }, g.last().limit, g.lastOrNull { it.altitude != null }?.altitude)
    }

    private fun limitOf(r: Reading) = when (val l = r.limit) {
        is Limit.Kmh -> l.value
        is Limit.None -> NO_LIMIT
        is Limit.Unknown -> 0
    }

    private fun altitudeOf(r: Reading) = r.altitude?.takeIf { it.isFinite() }

    companion object {
        private const val MAX_BINS = 1200
        /** [TripPoint.limitKmh] where no limit applies; 0 = unknown. The same numbers as in the core. */
        const val NO_LIMIT = -1
    }
}
