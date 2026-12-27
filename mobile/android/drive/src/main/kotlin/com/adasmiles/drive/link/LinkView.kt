package com.adasmiles.drive.link

import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.SharedMoment

/**
 * Decides what the second phone may show: never a state older than [MAX_AGE_S]. A state can be old because it was
 * measured long ago, because it was on its way for long, or because no other one came after it. All of that is
 * judged with the clock of this phone; the one of the other phone may show anything.
 *
 * No threads, no clock: `now` always comes from outside, in seconds.
 */
internal class LinkView {
    private val answers = DoubleArray(REMEMBERED)
    private val answered = IntArray(REMEMBERED) { NONE }
    private var last = NONE
    private var moment: SharedMoment? = null
    private var without: Receiving = Receiving.Connecting

    /** When the shown state gets too old. */
    var until = Double.NEGATIVE_INFINITY
        private set

    fun state(now: Double): Receiving = moment?.takeIf { now < until }?.let(Receiving::Connected) ?: without

    /** A new connection: numbers begin again. What is shown stays until it is too old. */
    fun opened() { answered.fill(NONE); last = NONE }

    /** To be called just before the answer to message [number] is sent. */
    fun answering(number: Int, now: Double) {
        answers[number.mod(REMEMBERED)] = now
        answered[number.mod(REMEMBERED)] = number
    }

    fun take(s: Message.State, now: Double) {
        if (s.number <= last) return
        last = s.number
        val slot = s.echo.mod(REMEMBERED)
        if (answered[slot] != s.echo) return
        // From our answer to here, less the time it lay over there: at least as long as this message was on its way.
        val way = (now - answers[slot] - s.heldMs / 1000.0).coerceAtLeast(0.0)
        // Whatever follows was not measured earlier, so it is good for at least as long as what came before it.
        until = maxOf(until, now + MAX_AGE_S - way - s.ageMs / 1000.0)
        if (now < until) { moment = s.moment; without = Receiving.Lost }
    }

    fun ended() { forget(Receiving.Ended) }
    fun otherVersion(app: String) { forget(Receiving.WrongVersion(app)) }

    private fun forget(instead: Receiving) {
        moment = null
        until = Double.NEGATIVE_INFINITY
        without = instead
    }

    companion object {
        const val MAX_AGE_S = 1.0
        private const val REMEMBERED = 16
        private const val NONE = -1
    }
}
