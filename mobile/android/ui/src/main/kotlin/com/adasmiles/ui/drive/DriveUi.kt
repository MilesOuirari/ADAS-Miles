package com.adasmiles.ui.drive

import androidx.compose.runtime.Immutable
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.ui.Format
import com.adasmiles.ui.Measure

/** The one thing the driver is told at a moment, most urgent first. */
@Immutable
sealed interface Message {
    /** Covers the picture: act now. */
    data class Critical(val kind: AlertKind) : Message
    data class Caution(val kind: AlertKind) : Message
    /** At the wheel for hours; stays for half a minute. */
    data object Rest : Message
    /** The car stands for so long that the camera rests. */
    data object Waiting : Message
    /** Something is missing, so warnings are not complete. */
    data class Trouble(val problem: Problem) : Message
    data class Info(val kind: AlertKind) : Message
    data class PoorSight(val sight: Sight, val reason: SightReason) : Message
    /** The camera still learns how it is mounted; [progress] 0..1. */
    data class Learning(val progress: Float) : Message
}

/** What only explains why warnings may be missing stays calm; what wants something from the driver is yellow. */
val Message.calm get() = this is Message.Info || this is Message.Learning || this is Message.Waiting || (this is Message.PoorSight && sight != Sight.BLIND)

/** Says by itself that no warning can come. */
internal val Message.saysSilent get() = (this is Message.Trouble && problem in DriveUiMaker.SILENCE) || (this is Message.PoorSight && sight == Sight.BLIND)

/** Limit as on the road sign. */
@Immutable
data class SignUi(/** null = end of a limit: the general rules apply. */ val kmh: Int?, val wetOnly: Boolean, val warn: Boolean)

/** Vehicle ahead. Exists only while its distance is reliable. */
@Immutable
data class GapUi(val distance: Measure, val time: Measure?, val close: Boolean)

@Immutable
data class DriveUi(
    val phase: DrivePhase = DrivePhase.IDLE,
    val demo: Boolean = false,
    /** Own speed from the camera alone. */
    val cameraOnly: Boolean = false,
    /** To compare with it. */
    val gpsSpeed: Int? = null,
    /** null = not known; the place stays empty. */
    val speed: Int? = null,
    /** Slow enough to look at the phone and to type. Unknown speed does not count as standing. */
    val standing: Boolean = false,
    val sign: SignUi? = null,
    /** The camera sees nothing now, also while [message] says something else. */
    val blind: Boolean = false,
    /** No warning can come: the camera does not see, its network does not run, or nobody would hear it. */
    val silent: Boolean = false,
    val gap: GapUi? = null,
    val message: Message? = null,
    val cost: String? = null,
    /** Present use, per 100 km or, while standing, per hour. */
    val use: Measure? = null,
    val distance: Measure = Measure("", ""),
    val duration: String = "",
) {
    /** Too fast is said by the sign and by the colour of the speed, not by words. */
    val tooFast get() = sign?.warn == true
}

/** Turns the state of a drive into what is shown. No Android, no clock: the same input gives the same picture. */
class DriveUiMaker {
    private var fast = false

    /** [offRoad]: there are neither lanes nor signs, so nothing is said about them. */
    fun make(state: DriveState, settings: Settings, pro: ProStatus, car: CarProfile, format: Format, offRoad: Boolean = false): DriveUi {
        val r = state.reading
        val speed = r?.speed?.takeIf { it.isFinite() && it >= 0 }?.toDouble()
        val sign = if (pro.has(ProFeature.SPEED_LIMITS) && !offRoad) r?.let { signOf(it, speed, settings) } else null
        val costs = pro.has(ProFeature.TRIP_COST)
        val standing = speed != null && speed < STANDING
        return DriveUi(
            phase = state.phase,
            demo = state.phase == DrivePhase.DEMO || r?.demo == true,
            cameraOnly = state.cameraOnly,
            gpsSpeed = state.gpsSpeed?.takeIf { it.isFinite() && it >= 0 }?.let { format.speedNumber(it.toDouble()) },
            speed = speed?.let(format::speedNumber),
            standing = standing,
            sign = sign,
            blind = r?.sight == Sight.BLIND,
            silent = state.phase != DrivePhase.DEMO && SILENCE.any { it in state.problems } || r?.sight == Sight.BLIND && !state.waiting,
            gap = r?.let { gapOf(it, format) },
            message = messageOf(state, tooFastShown = sign?.warn == true, offRoad),
            cost = if (costs) format.money(state.trip.cost) else null,
            use = state.energyNow?.takeIf { costs && it.isFinite() }?.let { if (standing) format.useStanding(it, car.energy) else format.use(it, car.energy) },
            distance = format.distance(state.trip.distanceM),
            duration = format.duration(state.trip.drivingS + state.trip.standingS),
        )
    }

    private fun signOf(r: Reading, speed: Double?, settings: Settings): SignUi? {
        val limit = r.limit
        if (limit !is Limit.Kmh) fast = false
        return when (limit) {
            is Limit.Unknown -> null
            is Limit.None -> SignUi(null, wetOnly = false, warn = false)
            is Limit.Kmh -> {
                val over = (speed ?: 0.0) * 3.6 - limit.value
                // Wider on the way back, so the sign does not flicker at the border.
                fast = over > settings.speedMarginKmh.coerceAtLeast(1) - if (fast) 2 else 0
                // Whether the road is wet is for the driver to judge.
                SignUi(limit.value, limit.wetOnly, warn = r.alert.kind == AlertKind.SPEEDING || (fast && !limit.wetOnly))
            }
        }
    }

    companion object {
        /** Metres per second. */
        const val STANDING = 1.0
        /** Seconds behind the vehicle ahead; the same limit as in the trip score. */
        private const val CLOSE = 1.0f

        private fun gapOf(r: Reading, format: Format): GapUi? {
            val metres = r.leadDistance?.takeIf { r.leadReliable && it.isFinite() && it >= 0 } ?: return null
            val time = r.headway?.takeIf { it.isFinite() && it in 0f..9.9f && (r.speed ?: 0f) > 5f }
            return GapUi(format.gap(metres.toDouble()), time?.let { format.seconds(it.toDouble()) }, close = time != null && time < CLOSE)
        }

        internal val SILENCE = listOf(Problem.NO_CAMERA_PERMISSION, Problem.CAMERA_FAILED, Problem.CAMERA_BUSY, Problem.MODEL_FAILED, Problem.TOO_HOT, Problem.SOUND_OFF)

        /** Without these the camera sees nothing, nobody hears its warnings, or nothing is recorded. The rest can wait until after the drive. */
        private val TROUBLE = SILENCE + listOf(
            Problem.NO_LOCATION_PERMISSION, Problem.LOCATION_OFF, Problem.NO_GYROSCOPE, Problem.NETWORKS_MISSING, Problem.STORAGE_FULL,
        )

        /**
         * One message at a time. Warnings about traffic always win; then what is missing, because silence would look
         * like "all clear"; then hints. A break is suggested in between, but only for half a minute. [tooFastShown]: sign and speed already say it, words would only cover more.
         */
        fun messageOf(state: DriveState, tooFastShown: Boolean = false, offRoad: Boolean = false): Message? {
            val r = state.reading
            val alert = r?.alert?.takeUnless { offRoad && (it.kind == AlertKind.LANE_DRIFT || it.kind == AlertKind.SPEEDING) }
            if (alert != null && alert.kind != AlertKind.NONE) {
                if (alert.level == AlertLevel.CRITICAL) return Message.Critical(alert.kind)
                val said = alert.kind == AlertKind.LIMITED_VIEW || (alert.kind == AlertKind.SPEEDING && tooFastShown)
                if (alert.level == AlertLevel.CAUTION && !said) return Message.Caution(alert.kind)
            }
            // Before what lasts, or a dark night would hide it for the whole drive.
            if (state.restAfterS != null) return Message.Rest
            // Nothing is missing while the car stands. Only a phone that is too hot keeps the camera off longer than that.
            if (state.waiting && Problem.TOO_HOT !in state.problems) return Message.Waiting
            if (state.phase != DrivePhase.DEMO) TROUBLE.firstOrNull { it in state.problems }?.let { return Message.Trouble(it) }
            if (r == null) return null
            if (alert != null && alert.level == AlertLevel.INFO && alert.kind !in setOf(AlertKind.NONE, AlertKind.LIMITED_VIEW, AlertKind.SPEEDING)) return Message.Info(alert.kind)
            if (r.sight != Sight.GOOD) return Message.PoorSight(r.sight, r.sightReason)
            if (!r.calibrated) return Message.Learning(r.calibration.takeIf { it.isFinite() }?.coerceIn(0f, 0.99f) ?: 0f)
            return null
        }
    }
}
