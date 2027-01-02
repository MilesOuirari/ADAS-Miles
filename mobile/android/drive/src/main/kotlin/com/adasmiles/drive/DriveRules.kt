package com.adasmiles.drive

import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import kotlin.math.abs
import kotlin.math.sqrt

/** Decides when a drive rests and when it is over although nobody pressed the button. */
internal class ParkedWatch {
    enum class Course {
        DRIVING,
        /** The car stands for so long that the camera may rest until it moves. */
        WAITING,
        OVER,
    }

    /** Time of the last movement, or the start. Totals end here if the drive ends by itself. */
    var lastMoved = -1.0
        private set
    /** The drive is over because the driver left the car: he needs no word about it. */
    var leftCar = false
        private set
    private var lostSince = -1.0
    private var waiting = false
    /** Last time the speed was more than that of a walk. */
    private var lastFast = 0.0
    /** Seconds since then that shook like steps. */
    private var steps = 0
    private val holder = HolderWatch()
    /** Seconds somebody walked with the phone since the car stands. Back in its holder it soon counts as never taken. */
    private var walked = 0

    /**
     * Once per second. `speed` null = unknown; then shaking decides, because GPS is silent in tunnels and
     * garages. Rolling along in a jam is driving, walking off with the phone is not: every step
     * shakes it. `carGone` = the chosen car's Bluetooth disconnected during this drive. In a jam that only means that somebody
     * switched off the engine or the radio: as long as the phone sits in its holder the drive goes on. Whoever leaves the
     * car takes it along. `gravity` in the axes of the phone tells whether it still sits as it did while driving.
     * `offRoad`: bad ground shakes like steps, and who creeps over stones drives. But the same is measured by who walks around with
     * the phone upright in his hand. So shaking is no driving any more when the radio of the car is gone, and without a charger
     * when nothing was faster than a walk for [ON_FOOT_S].
     */
    fun update(seconds: Double, speed: Float?, shaking: Float?, charging: Boolean, carGone: Boolean, gravity: FloatArray? = null, offRoad: Boolean = false): Course {
        val walking = shaking != null && shaking >= WALKING
        val out = gravity != null && holder.isOut(gravity)
        walked = (walked + if (out && walking) 1 else if (!out && !walking) -BACK else 0).coerceIn(0, 2 * WALKED_S)
        // A closed road is a place to stretch one's legs, so carrying the phone around ends nothing. But the car that moves
        // next may be a train: then only the phone back in its holder counts.
        val taken = waiting && out
        val away = taken && walked >= WALKED_S
        if (lastMoved < 0 || (speed != null && speed >= DRIVING)) { lastFast = seconds; steps = 0 } else if (walking) steps++
        val onFoot = carGone || (!charging && seconds - lastFast >= ON_FOOT_S && steps >= WALKED_S)
        if (away && speed != null && speed >= RIDING) return Course.OVER
        val moving = when {
            away -> false
            offRoad && !out -> if (onFoot) (speed ?: 0f) >= DRIVING || ((speed ?: 0f) >= CREEPING && shaking != null && !walking)
                else (speed ?: 0f) >= CREEPING || (shaking ?: 0f) >= SHAKING
            // Steps and hands shake it too. In a pocket a day at work would never end.
            speed == null -> (shaking ?: 0f) >= SHAKING && !taken && !(out && walking)
            else -> speed >= DRIVING || (speed >= ROLLING && shaking != null && !walking && !taken)
        }
        if (moving || lastMoved < 0) {
            lastMoved = seconds
            walked = 0
            gravity?.let(holder::learn)
        }
        if (!carGone) lostSince = -1.0 else if (lostSince < 0) lostSince = seconds
        val still = seconds - lastMoved
        leftCar = lostSince >= 0 && seconds - lostSince >= LOST_S && still >= LOST_S && walked >= WALKED_S
        if (leftCar) return Course.OVER
        // Many sockets stay on after parking, so charging only makes the wait longer. Out of its holder the phone may hang
        // on a charger anywhere.
        val inCar = charging && !out
        waiting = !inCar && still >= PARKED_S
        return if (still >= if (inCar) CHARGING_S else WAITED_S) Course.OVER else if (waiting) Course.WAITING else Course.DRIVING
    }

    companion object {
        const val PARKED_S = 300.0
        /** Most closed roads are open again by then, and it costs the battery only a few percent. */
        const val WAITED_S = 2700.0
        const val CHARGING_S = 3600.0
        const val LOST_S = 20.0
        /** Nobody climbs over rocks for so long without a few metres of better ground. */
        const val ON_FOOT_S = 1200.0
        private const val DRIVING = 2.5f
        private const val ROLLING = 1f
        private const val CREEPING = 0.5f
        private const val SHAKING = 0.3f
        private const val WALKING = 1f
        /** Faster than anybody runs. */
        private const val RIDING = 7f
        private const val WALKED_S = 10
        private const val BACK = 4
    }
}

/** Learns from gravity how the phone sits in its holder while the car moves. */
private class HolderWatch {
    private val usual = FloatArray(3)
    private var learned = 0

    fun learn(gravity: FloatArray) {
        // Braking and bends tilt it for a moment; only the mean of a minute counts.
        val share = maxOf(1f / ++learned, SLOWLY)
        for (i in 0..2) usual[i] += (gravity[i] - usual[i]) * share
    }

    fun isOut(gravity: FloatArray): Boolean {
        fun size(v: FloatArray) = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
        val both = size(usual) * size(gravity)
        return both > 0 && usual[0] * gravity[0] + usual[1] * gravity[1] + usual[2] * gravity[2] < both * TILTED
    }

    private companion object {
        const val SLOWLY = 1 / 60f
        /** Cosine of 30 degrees: more than a car that drives off adds to a phone that was put back a little differently. */
        const val TILTED = 0.866f
    }
}

/** Very hard braking, or a critical warning together with strong braking in either order: the moment is worth keeping. */
internal class IncidentTrigger {
    private var warned = -1e9
    private var braked = -1e9
    private var fired = -1e9
    private var hardSince = Double.MAX_VALUE

    fun update(r: Reading): Boolean {
        if (r.alert.level == AlertLevel.CRITICAL) warned = r.time
        if (r.acceleration <= STRONG_BRAKING) braked = r.time
        hardSince = if (r.acceleration <= HARD_BRAKING) minOf(hardSince, r.time) else Double.MAX_VALUE
        val together = abs(warned - braked) <= TOGETHER_S && r.time - maxOf(warned, braked) <= 0.5
        val hit = (together || r.time - hardSince >= HARD_S) && r.time - fired >= AGAIN_S
        if (hit) fired = r.time
        return hit
    }

    private companion object {
        const val STRONG_BRAKING = -5f
        const val HARD_BRAKING = -6f
        /** Longer than a pothole. */
        const val HARD_S = 0.3
        const val TOGETHER_S = 3.0
        const val AGAIN_S = 30.0
    }
}

/** The settings a drive works with: without Pro no sound may warn of a speed limit that the display does not show. */
internal fun within(s: Settings, pro: ProStatus) = if (pro.has(ProFeature.SPEED_LIMITS)) s else s.copy(warnSpeeding = false)
