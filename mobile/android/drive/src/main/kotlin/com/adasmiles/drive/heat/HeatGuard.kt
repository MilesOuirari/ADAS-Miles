package com.adasmiles.drive.heat

/** Measured values; null = the phone does not tell. */
internal data class Heat(
    /** PowerManager.THERMAL_STATUS_*: 0 none, 1 light, 2 moderate, 3 severe and above. */
    val status: Int? = null,
    /** Forecast for the next seconds, 1.0 = severe. */
    val headroom: Float? = null,
    val batteryC: Float? = null,
    /** Exposure to finished result; null while no pictures are analysed. */
    val latencyMs: Float? = null,
)

internal data class HeatPlan(
    /** 0 = saving power, 1 = normal, 2 = full. */
    val tier: Int,
    /** The same for the network that sees the street around. No warning needs it, so it is the first to step back. */
    val street: Int,
    /** False = the camera must rest; speed and trip go on. */
    val camera: Boolean,
)

/**
 * Chooses how much the phone may work. Down at once, up again only after a minute with
 * some reserve, so the app does not swing between two states. A phone that is too slow for
 * a tier gets a longer pause before every new attempt. The street around rests before
 * anything that warnings need.
 */
internal class HeatGuard(startTier: Int = 1) {
    private var level = startTier.coerceIn(0, 2)
    private var coolSince = -1.0
    private var slowSince = -1.0
    private var street = level
    private var streetCoolSince = -1.0
    private var speedCap = 2
    private var streetCap = 2
    private var nextTry = 0.0
    private var lastStep = -1e9
    private var pause = FIRST_PAUSE_S

    /**
     * The heat alone, for work that has nothing to do with the warnings: a cool phone that is only slow, or that is to save power because
     * the driver wants it, is not hot. And a hot one is, also while it saves power.
     */
    var hot = false
        private set
    private var hotUntil = -1.0

    val plan get() = HeatPlan(level.coerceAtLeast(0), street.coerceIn(0, level.coerceAtLeast(0)), level >= 0)

    /** Call about once per second. `saving` = the driver asked for low power use. */
    fun update(seconds: Double, heat: Heat, saving: Boolean): HeatPlan {
        watchSpeed(seconds, heat.latencyMs)
        watchHeat(seconds, heat)
        val cap = if (saving) 0 else speedCap
        val now = minOf(allowed(heat, 0f), cap)
        // With reserve: what would be allowed if the phone were slightly warmer.
        val later = minOf(allowed(heat, 1f), cap)
        if (now < level) {
            level = now
            coolSince = -1.0
        } else if (later > level) {
            if (coolSince < 0) coolSince = seconds
            if (seconds - coolSince >= if (level < 0) REST_S else UP_S) {
                level++
                coolSince = -1.0
            }
        } else coolSince = -1.0
        updateStreet(seconds, minOf(later, streetCap), minOf(allowed(heat, 2f), cap, streetCap))
        return plan
    }

    /** As if the phone were a little warmer than it is: so it goes down earlier. */
    private fun updateStreet(seconds: Double, now: Int, later: Int) {
        if (now < street || level < street) {
            street = minOf(now, level)
            streetCoolSince = -1.0
        } else if (later > street) {
            if (streetCoolSince < 0) streetCoolSince = seconds
            if (seconds - streetCoolSince >= UP_S && level > street) { street++; streetCoolSince = -1.0 }
        } else streetCoolSince = -1.0
    }

    private fun allowed(h: Heat, reserve: Float): Int {
        var a = when (h.status ?: 0) { 0 -> 2; 1 -> 1; 2 -> 0; else -> -1 }
        h.headroom?.takeIf { it.isFinite() }?.let {
            val r = it + reserve * 0.05f
            a = minOf(a, if (r >= 0.95f) 0 else if (r >= 0.85f) 1 else 2)
        }
        h.batteryC?.takeIf { it in -30f..100f }?.let {
            val b = it + reserve * 2f
            a = minOf(a, if (b >= 50f) -1 else if (b >= 46f) 0 else if (b >= 42f) 1 else 2)
        }
        return a
    }

    private fun watchHeat(seconds: Double, heat: Heat) {
        if (allowed(heat, 0f) <= 0) hot = true
        if (!hot || allowed(heat, 1f) <= 0) hotUntil = -1.0
        else if (hotUntil < 0) hotUntil = seconds + UP_S
        else if (seconds >= hotUntil) hot = false
    }

    private fun watchSpeed(seconds: Double, latency: Float?) {
        val limit = if (level >= 2) SLOW_FULL_MS else SLOW_NORMAL_MS
        if (latency == null || !latency.isFinite() || latency < limit || level <= 0) slowSince = -1.0
        else if (slowSince < 0) slowSince = seconds
        else if (seconds - slowSince >= SLOW_FOR_S) {
            // Perhaps it is enough if the street around takes no time from the rest.
            if (street > 0) streetCap = street - 1 else speedCap = level - 1
            slowSince = -1.0
            nextTry = seconds + pause
            // Several steps in a row are one attempt.
            if (seconds - lastStep > UP_S) pause = (pause * 2).coerceAtMost(LONGEST_PAUSE_S)
            lastStep = seconds
        }
        if ((speedCap < 2 || streetCap < 2) && seconds >= nextTry) {
            if (speedCap < 2) speedCap++ else streetCap++
            nextTry = seconds + pause
        }
    }

    private companion object {
        const val UP_S = 60.0
        const val REST_S = 120.0
        const val SLOW_FULL_MS = 130f
        const val SLOW_NORMAL_MS = 200f
        const val SLOW_FOR_S = 5.0
        const val FIRST_PAUSE_S = 180.0
        const val LONGEST_PAUSE_S = 1800.0
    }
}
