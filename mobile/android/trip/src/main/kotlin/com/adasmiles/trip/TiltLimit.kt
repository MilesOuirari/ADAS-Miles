package com.adasmiles.trip

import kotlin.math.abs
import kotlin.math.roundToInt

/** A whole number that stays until the value has really left it. Ten times per second it would flicker between two of them otherwise. */
class Steady(private val step: Int) {
    private var last: Int? = null
    fun of(x: Float?): Int? {
        if (x == null || !x.isFinite()) last = null
        else if (last.let { it == null || abs(x - it) > 0.7f * step }) last = (x / step).roundToInt() * step
        return last
    }
}

/**
 * One lean of the car against the driver's own limit. It looks at the number that is shown, and screen and sound both ask it:
 * so number, colour and tone never contradict each other.
 */
class TiltLimit {
    private val number = Steady(1)
    /** Whole degrees, the sign as in OffRoad; null = not known. */
    var degrees: Int? = null; private set
    var over = false; private set

    fun update(x: Float?, limit: Int) {
        val n = number.of(x)
        // Wider on the way back, or the warning would flicker on bumps.
        over = n != null && if (over) abs(n) > limit - BACK else abs(n) >= limit
        degrees = n
    }

    private companion object {
        /** Degrees below the limit at which its warning ends. */
        const val BACK = 2
    }
}
