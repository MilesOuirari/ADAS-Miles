package com.adasmiles.trip

import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus

/**
 * Who may use the Pro functions. In doubt the driver gets them: somebody who paid must never be locked out because
 * of a missing network or a wrong clock.
 */
object ProRules {
    const val TRIAL_DAYS = 14
    /** So long a subscription counts after the store last confirmed it. */
    const val GRACE_DAYS = 14
    private const val DAY_MS = 86_400_000L
    /**
     * If the latest time ever seen is further than this after the end of a pass, the clock was wrong for a while, for
     * example after an empty battery. In doubt for the driver: he has paid.
     */
    private const val WRONG_MS = 2 * DAY_MS

    /**
     * All times are milliseconds of the wall clock.
     * @param firstStart first start of the app; 0 = not known yet
     * @param latestSeen latest time ever seen, protects the trial and the pass against a clock that was set back
     * @param subscribed last answer of the store
     * @param passUntil end of a bought pass
     * @param confirmedAt when the store gave that answer; null = just now
     */
    fun status(firstStart: Long, latestSeen: Long, now: Long, subscribed: Boolean, passUntil: Long?, confirmedAt: Long? = null): ProStatus {
        if (subscribed && (confirmedAt == null || withinGrace(confirmedAt, now))) return ProStatus(ProKind.SUBSCRIBED)

        if (passUntil != null) {
            val wrong = latestSeen - passUntil > WRONG_MS
            val left = daysLeft(passUntil, if (wrong) now else maxOf(now, latestSeen))
            if (left > 0) return ProStatus(ProKind.PASS, left)
        }

        if (firstStart <= 0) return ProStatus(ProKind.TRIAL, TRIAL_DAYS)
        // Before the first start there was no app: the clock was set back.
        if (now < firstStart - DAY_MS) return ProStatus(ProKind.FREE)
        val left = daysLeft(firstStart + TRIAL_DAYS * DAY_MS, maxOf(now, latestSeen))
        return if (left > 0) ProStatus(ProKind.TRIAL, minOf(left, TRIAL_DAYS)) else ProStatus(ProKind.FREE)
    }

    /**
     * True while the last answer of the store still counts without a new one. A clock before that answer cannot be right,
     * so it is no reason to take away a subscription: the store is asked again as soon as there is a network.
     */
    fun withinGrace(confirmedAt: Long, now: Long) = now - confirmedAt <= GRACE_DAYS * DAY_MS

    /** Days begun until [end]: 1 on the last day, 0 afterwards. */
    private fun daysLeft(end: Long, now: Long): Int = if (end <= now) 0 else ((end - now + DAY_MS - 1) / DAY_MS).coerceAtMost(Int.MAX_VALUE.toLong()).toInt()
}
