package com.adasmiles.trip

import com.adasmiles.contracts.TipKind
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min

/**
 * What a calmer way of driving the same road would have saved. The model runs a second time over the same metres:
 * rolling earlier before a stop, speeding up more gently, at most 120 km/h, no engine running through a long wait.
 * If the calmer way is no cheaper, nothing is claimed.
 */
internal class Savings(private val model: EnergyModel) {
    private class Step(val v0: Double, val v1: Double, val slope: Double, val dt: Double, val used: Double) {
        val metres get() = (v0 + v1) / 2 * dt
        val change get() = (v1 - v0) / dt
    }

    private val sums = HashMap<TipKind, Double>()
    private val recent = ArrayDeque<Step>()
    /** Steps of the braking or accelerating that is going on. */
    private val phase = ArrayList<Step>()
    private var waiting = 0.0

    fun byTip(): Map<TipKind, Double> = sums.filterValues { it > 0 }

    fun add(v0: Double, v1: Double, slope: Double, dt: Double) {
        val s = Step(v0, v1, slope, dt, model.step(v0, v1, slope, dt))
        topSpeed(s)
        wait(s)
        val direction = if (s.change < -0.5) -1 else if (s.change > 0.5) 1 else 0
        val current = phase.firstOrNull()?.let { if (it.change < 0) -1 else 1 } ?: 0
        if (direction != current) finishPhase()
        if (direction != 0) phase += s else {
            recent += s
            if (recent.size > REMEMBERED) recent.removeFirst()
        }
    }

    private fun save(tip: TipKind, amount: Double) { sums[tip] = (sums[tip] ?: 0.0) + amount }

    private fun topSpeed(s: Step) {
        if (max(s.v0, s.v1) <= CALM_TOP) return
        val v0 = min(s.v0, CALM_TOP)
        val v1 = min(s.v1, CALM_TOP)
        save(TipKind.LOWER_TOP_SPEED, s.used - model.step(v0, v1, s.slope, s.metres / ((v0 + v1) / 2)))
    }

    /** Waits at traffic lights are normal; beyond [SHORT_WAIT_S] switching off pays. */
    private fun wait(s: Step) {
        if (s.v1 > 0.3) { waiting = 0.0; return }
        waiting += s.dt
        if (waiting > SHORT_WAIT_S) save(TipKind.SWITCH_OFF_ENGINE, max(0.0, s.used))
    }

    private fun finishPhase() {
        if (phase.isEmpty()) return
        val v0 = phase.first().v0
        val v1 = phase.last().v1
        val strength = (v1 - v0) / phase.sumOf { it.dt }
        if (v0 - v1 > 4 && strength < -HARD_BRAKING) brakeEarlier(v0, v1) else if (v1 - v0 > 4 && strength > BRISK_START) startGently(v0, v1)
        recent.clear()
        phase.clear()
    }

    /** Foot off the pedal earlier: takes the road before the braking from the steps driven at the same speed. */
    private fun brakeEarlier(v0: Double, v1: Double) {
        val braked = phase.sumOf { it.metres }
        val wanted = (v0 * v0 - v1 * v1) / 2 / ROLLING_OUT
        var room = 0.0
        var used = phase.sumOf { it.used }
        for (s in recent.reversed()) {
            if (room + braked >= wanted || abs(s.v1 - v0) > 0.15 * v0) break
            room += s.metres
            used += s.used
        }
        if (room < 5) return
        save(TipKind.BRAKE_EARLIER, used - even(v0, v1, room + braked, slope(phase)))
    }

    /** The brisk start is compared with a gentle one that ends at the same place and speed. */
    private fun startGently(v0: Double, v1: Double) {
        val metres = phase.sumOf { it.metres }
        val gentle = max(metres, (v1 * v1 - v0 * v0) / 2 / GENTLE_START)
        val slope = slope(phase)
        val brisk = phase.sumOf { it.used } + model.steady(v1, slope) * (gentle - metres) / v1
        save(TipKind.START_GENTLY, brisk - even(v0, v1, gentle, slope))
    }

    private fun slope(steps: List<Step>) = steps.sumOf { it.slope * it.metres } / max(steps.sumOf { it.metres }, 0.1)

    /** Use for a speed that changes evenly over [metres]. */
    private fun even(v0: Double, v1: Double, metres: Double, slope: Double): Double {
        val seconds = metres / ((v0 + v1) / 2)
        val n = max(1, seconds.toInt())
        return (0 until n).sumOf { i -> model.step(v0 + (v1 - v0) * i / n, v0 + (v1 - v0) * (i + 1) / n, slope, seconds / n) }
    }

    private companion object {
        const val REMEMBERED = 30
        /** 120 km/h; the recommended speed on German motorways is 130. */
        const val CALM_TOP = 120 / 3.6
        const val SHORT_WAIT_S = 60.0
        const val HARD_BRAKING = 1.4
        const val BRISK_START = 1.8
        /** A car rolling in gear with a touch of the brake. */
        const val ROLLING_OUT = 0.8
        const val GENTLE_START = 1.2
    }
}
