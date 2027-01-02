package com.adasmiles.drive.camera

/** Range of pictures per second for the automatic exposure. */
internal data class Rate(val low: Int, val high: Int)

/**
 * Pictures per second: 15 to 20 keep the phone cool. In the dark that would allow an
 * exposure of 1/15 s and smear signs, so the camera then runs at 30, which caps it at 1/30 s.
 */
internal class PictureRate(private val offered: List<Rate>) {
    @Volatile var dark = false
        private set
    private var differsSince = -1.0

    val rate: Rate? get() = if (dark) sharp() else calm()

    /** Exposure of a new picture. Returns true if [rate] changed. */
    fun update(seconds: Double, exposureNanos: Long): Boolean {
        val differs = if (dark) exposureNanos < BRIGHT_NANOS else exposureNanos > DARK_NANOS
        if (!differs) { differsSince = -1.0; return false }
        if (differsSince < 0) differsSince = seconds
        if (seconds - differsSince < if (dark) 10.0 else 1.0) return false
        val before = rate
        dark = !dark
        differsSince = -1.0
        return rate != before
    }

    private fun calm(): Rate? = offered.filter { it.high in 15..20 && it.low >= 7 }.maxWithOrNull(compareBy({ it.high }, { it.low }))
        ?: offered.filter { it.high in 21..30 && it.low >= 7 }.minWithOrNull(compareBy({ it.high }, { -it.low }))
        ?: offered.maxByOrNull { it.high }

    private fun sharp(): Rate? = offered.filter { it.high in 24..30 }.maxWithOrNull(compareBy({ it.low }, { it.high })) ?: calm()

    private companion object {
        const val DARK_NANOS = 34_000_000L
        const val BRIGHT_NANOS = 16_000_000L
    }
}

/** Halves the 30 pictures per second of a dark road when the phone should save work. The engine skips more in the lowest tier. */
internal class PicturePace {
    @Volatile var tier = 1
    /** The off-road mode can do nothing with more than 20 per second, in no tier. */
    @Volatile var offRoad = false
    private var last = Long.MIN_VALUE / 2

    fun take(nanos: Long): Boolean {
        if ((tier < 2 || offRoad) && nanos - last < GAP) return false
        last = nanos
        return true
    }

    private companion object { const val GAP = 45_000_000L }
}
