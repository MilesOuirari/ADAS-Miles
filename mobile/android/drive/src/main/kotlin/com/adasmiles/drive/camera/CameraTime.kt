package com.adasmiles.drive.camera

/** Camera time stamps on the clock of the other sensors (elapsedRealtimeNanos). */
internal object CameraTime {
    /**
     * `stamp` is the start of the exposure. It either counts like elapsedRealtimeNanos
     * (`realtime`) or like System.nanoTime, which stands still while the phone sleeps.
     * A few phones claim the wrong one: then the clock that gives a possible age wins.
     */
    fun toElapsed(stamp: Long, realtime: Boolean, nowElapsed: Long, nowNano: Long): Long {
        val sleep = nowElapsed - nowNano
        val claimed = if (realtime) stamp else stamp + sleep
        val other = if (realtime) stamp + sleep else stamp
        fun possible(t: Long) = nowElapsed - t in -5_000_000L..MAX_AGE
        return if (!possible(claimed) && possible(other)) other else claimed
    }

    /** Moment the middle row was half exposed. Rows start one after the other within `skew`. */
    fun middle(start: Long, exposure: Long, skew: Long) = start + exposure / 2 + skew / 2

    private const val MAX_AGE = 2_000_000_000L
}

/** How one picture was taken: exposure of a row, and from the first row to the last. 0 = not known. Nanoseconds. */
internal data class Exposure(val nanos: Long, val readout: Long) {
    /** From the start to the middle of it. */
    val shift get() = CameraTime.middle(0, nanos, readout)
}

/** Remembers the exposure of the last pictures: results and pictures arrive in any order. */
internal class ExposureLog {
    private val stamps = LongArray(SIZE)
    private val exposures = Array(SIZE) { NONE }
    private var count = 0

    @Synchronized fun add(stamp: Long, exposure: Long, skew: Long) {
        val i = count++ % SIZE
        stamps[i] = stamp
        exposures[i] = Exposure(exposure.coerceIn(0, MAX), skew.coerceIn(0, MAX))
    }

    /** That of the latest picture if this one is not known yet. */
    @Synchronized fun of(stamp: Long): Exposure {
        for (i in 0 until minOf(count, SIZE)) if (stamps[i] == stamp) return exposures[i]
        return if (count == 0) NONE else exposures[(count - 1) % SIZE]
    }

    private companion object { const val SIZE = 16; const val MAX = 200_000_000L; val NONE = Exposure(0, 0) }
}
