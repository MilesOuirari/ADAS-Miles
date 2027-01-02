package com.adasmiles.drive.alerts

import kotlin.math.PI
import kotlin.math.exp
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/** Every sound of the app. The more urgent, the higher, faster and harder. */
internal enum class Tone {
    /** Soft single bell: something to know. */
    NOTE,
    /** Two falling bells: the camera cannot see enough. */
    SIGHT,
    /** Three light rising notes: the car ahead has left. */
    GO,
    /** Two equal short bells: faster than allowed. */
    SPEED,
    /** Deep rattle like a rumble strip: leaving the lane. */
    LANE,
    /** Low, high, low, like something that rocks: the car leans as far as the driver has allowed. */
    TILT,
    /** Firm double beep: too close, closing in. */
    CAUTION,
    /** Six hard, fast, high beeps: brake now. */
    BRAKE,
    /** Like [BRAKE] but swinging between two pitches: a person is ahead. */
    PERSON,
}

/** Builds the sounds from sine waves: nothing to load, nothing to license, and they start without silence. */
internal object ToneMaker {
    const val RATE = 48_000

    private class Note(val atMs: Int, val lengthMs: Int, val hz: Double, val gain: Double, val hard: Boolean)

    private fun notes(tone: Tone): List<Note> = when (tone) {
        Tone.NOTE -> listOf(Note(0, 420, 784.0, 0.5, false))
        Tone.SIGHT -> listOf(Note(0, 260, 659.0, 0.5, false), Note(180, 420, 494.0, 0.5, false))
        Tone.GO -> listOf(Note(0, 180, 523.0, 0.45, false), Note(110, 180, 659.0, 0.45, false), Note(220, 380, 784.0, 0.5, false))
        Tone.SPEED -> listOf(Note(0, 200, 988.0, 0.55, false), Note(190, 360, 988.0, 0.55, false))
        Tone.LANE -> List(8) { Note(it * 55, 38, 185.0, 0.9, true) }
        Tone.TILT -> listOf(Note(0, 190, 392.0, 0.5, false), Note(160, 190, 523.0, 0.5, false), Note(320, 340, 392.0, 0.5, false))
        Tone.CAUTION -> listOf(Note(0, 130, 1319.0, 0.8, true), Note(180, 170, 1319.0, 0.8, true))
        Tone.BRAKE -> List(6) { Note(it * 125, 85, 2093.0, 1.0, true) }
        Tone.PERSON -> List(6) { Note(it * 125, 105, if (it % 2 == 0) 2349.0 else 1760.0, 1.0, true) }
    }

    fun millis(tone: Tone) = notes(tone).maxOf { it.atMs + it.lengthMs }

    /** 16 bit mono samples. */
    fun samples(tone: Tone): ShortArray {
        val mix = DoubleArray(millis(tone) * RATE / 1000)
        for (n in notes(tone)) {
            val from = n.atMs * RATE / 1000
            val count = n.lengthMs * RATE / 1000
            for (i in 0 until count) {
                val t = i.toDouble() / RATE
                val left = (count - 1 - i).toDouble() / RATE
                val turn = 2 * PI * n.hz * t
                val wave = if (n.hard) (sin(turn) + 0.45 * sin(2 * turn) + 0.3 * sin(3 * turn) + 0.15 * sin(5 * turn)) / 1.45
                else (sin(turn) + 0.18 * sin(2 * turn) + 0.06 * sin(4 * turn)) / 1.1
                // A short ramp avoids clicks without delaying the start.
                val shape = min(1.0, t / 0.002) * min(1.0, left / 0.008) * if (n.hard) 1.0 else exp(-t * 7)
                mix[from + i] += wave * shape * n.gain
            }
        }
        return ShortArray(mix.size) { (mix[it].coerceIn(-1.0, 1.0) * 32000).roundToInt().toShort() }
    }
}
