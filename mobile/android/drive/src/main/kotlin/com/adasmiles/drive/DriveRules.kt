package com.adasmiles.drive

import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import kotlin.math.abs

/** Decides when a drive is over although nobody pressed the button. */
internal class ParkedWatch {
    /** Time of the last movement, or the start. Totals end here if the drive ends by itself. */
    var lastMoved = -1.0
        private set
    private var lostSince = -1.0

    /**
     * `speed` null = unknown; then shaking decides, because GPS is silent in tunnels and
     * garages. Walking off with the phone does not count as driving. `carGone` = the chosen
     * car's Bluetooth disconnected during this drive.
     */
    fun update(seconds: Double, speed: Float?, shaking: Float?, charging: Boolean, carGone: Boolean): Boolean {
        val moving = if (speed != null) speed >= DRIVING else (shaking ?: 0f) >= SHAKING
        if (moving || lastMoved < 0) lastMoved = seconds
        if (!carGone) lostSince = -1.0 else if (lostSince < 0) lostSince = seconds
        val still = seconds - lastMoved
        if (lostSince >= 0 && seconds - lostSince >= LOST_S && still >= LOST_S) return true
        // Many sockets stay on after parking, so charging only makes the wait longer.
        return still >= if (charging) CHARGING_S else PARKED_S
    }

    companion object {
        const val PARKED_S = 300.0
        const val CHARGING_S = 3600.0
        const val LOST_S = 20.0
        private const val DRIVING = 2.5f
        private const val SHAKING = 0.3f
    }
}

/** A critical warning together with strong braking, in either order: the moment is worth keeping. */
internal class IncidentTrigger {
    private var warned = -1e9
    private var braked = -1e9
    private var fired = -1e9

    fun update(r: Reading): Boolean {
        if (r.alert.level == AlertLevel.CRITICAL) warned = r.time
        if (r.acceleration <= STRONG_BRAKING) braked = r.time
        val hit = abs(warned - braked) <= TOGETHER_S && r.time - maxOf(warned, braked) <= 0.5 && r.time - fired >= AGAIN_S
        if (hit) fired = r.time
        return hit
    }

    private companion object {
        const val STRONG_BRAKING = -5f
        const val TOGETHER_S = 3.0
        const val AGAIN_S = 30.0
    }
}

/** The settings a drive works with: without Pro no sound may warn of a speed limit that the display does not show. */
internal fun within(s: Settings, pro: ProStatus) = if (pro.has(ProFeature.SPEED_LIMITS)) s else s.copy(warnSpeeding = false)
