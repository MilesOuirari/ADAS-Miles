package com.adasmiles.drive.alerts

import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings

/** What to play and how to vibrate for one alert. */
internal data class Cue(
    val tone: Tone?,
    /** Milliseconds of pause and vibration in turn; null = none. */
    val buzz: LongArray?,
    val level: AlertLevel,
    val volume: Float,
) {
    override fun equals(other: Any?) = other is Cue && tone == other.tone && level == other.level && volume == other.volume && buzz.contentEquals(other.buzz)
    override fun hashCode() = 31 * tone.hashCode() + volume.hashCode()
}

/** Off the road there are neither lanes nor signs. The screen says nothing about them then, so nothing is heard either. */
internal fun Reading.alertFor(s: Settings) =
    if (s.offRoad && !demo && (alert.kind == AlertKind.LANE_DRIFT || alert.kind == AlertKind.SPEEDING)) Alert.None else alert

/** Every alert sounds once, more urgent ones interrupt, less urgent ones never do. */
internal class AlertPolicy {
    private var serial = 0L
    private var level = AlertLevel.NONE
    private var busyUntil = 0.0
    private var busyLevel = AlertLevel.NONE

    /** null = nothing to do. `inCall`: gentle hints must not beep into a phone call. */
    fun next(a: Alert, s: Settings, seconds: Double, inCall: () -> Boolean): Cue? {
        if (a.kind == AlertKind.NONE || a.level == AlertLevel.NONE) return null
        // The same alert counts again only when it became more urgent.
        if (a.serial == serial && a.level <= level) return null
        serial = a.serial
        level = a.level
        if (seconds < busyUntil && a.level < busyLevel) return null

        val quiet = !s.sound || (s.volume <= 0f && a.level != AlertLevel.CRITICAL) || (a.level == AlertLevel.INFO && inCall())
        val tone = if (quiet) null else tone(a)
        val buzz = if (s.vibration) buzz(a.level) else null
        if (tone == null && buzz == null) return null
        busyLevel = a.level
        busyUntil = seconds + (tone?.let(ToneMaker::millis) ?: 0) / 1000.0
        // Loudness is felt on a square scale; an emergency stays audible at the lowest setting.
        val volume = (s.volume * s.volume).coerceAtLeast(if (a.level == AlertLevel.CRITICAL) MIN_CRITICAL else 0f)
        return Cue(tone, buzz, a.level, volume)
    }

    /** A gentle sound that belongs to no alert. Never into a warning or a phone call. */
    fun hint(s: Settings, seconds: Double, inCall: () -> Boolean): Cue? {
        if (seconds < busyUntil || !s.sound || s.volume <= 0f || inCall()) return null
        busyLevel = AlertLevel.INFO
        busyUntil = seconds + ToneMaker.millis(Tone.NOTE) / 1000.0
        return Cue(Tone.NOTE, if (s.vibration) buzz(AlertLevel.INFO) else null, AlertLevel.INFO, s.volume * s.volume)
    }

    fun busy(seconds: Double) = seconds < busyUntil

    /** The driver's own limit of the tilt meter. It waits for every other sound, see [busy]; into a phone call it only vibrates. */
    fun tilt(s: Settings, seconds: Double, inCall: () -> Boolean): Cue? {
        val tone = if (!s.sound || s.volume <= 0f || inCall()) null else Tone.TILT
        val buzz = if (s.vibration) buzz(AlertLevel.CAUTION) else null
        if (tone == null && buzz == null) return null
        busyLevel = AlertLevel.INFO
        busyUntil = seconds + (tone?.let(ToneMaker::millis) ?: 0) / 1000.0
        return Cue(tone, buzz, AlertLevel.INFO, s.volume * s.volume)
    }

    fun reset() { serial = 0; level = AlertLevel.NONE; busyUntil = 0.0; busyLevel = AlertLevel.NONE }

    private fun tone(a: Alert) = when (a.kind) {
        AlertKind.PERSON_AHEAD -> if (a.level == AlertLevel.CRITICAL) Tone.PERSON else Tone.CAUTION
        AlertKind.CLOSING_IN, AlertKind.TOO_CLOSE -> when (a.level) {
            AlertLevel.CRITICAL -> Tone.BRAKE
            AlertLevel.CAUTION -> Tone.CAUTION
            else -> Tone.NOTE
        }
        AlertKind.SPEEDING -> Tone.SPEED
        AlertKind.LANE_DRIFT -> Tone.LANE
        AlertKind.LEAD_MOVED -> Tone.GO
        AlertKind.LIMITED_VIEW -> Tone.SIGHT
        AlertKind.NONE -> null
    }

    private fun buzz(level: AlertLevel) = when (level) {
        AlertLevel.CRITICAL -> longArrayOf(0, 120, 50, 120, 50, 120, 50, 200)
        AlertLevel.CAUTION -> longArrayOf(0, 120, 80, 120)
        else -> longArrayOf(0, 60)
    }

    private companion object { const val MIN_CRITICAL = 0.5f }
}
