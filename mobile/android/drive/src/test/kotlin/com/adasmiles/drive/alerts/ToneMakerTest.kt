package com.adasmiles.drive.alerts

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin
import kotlin.math.sqrt

class ToneMakerTest {
    private val all = Tone.entries.associateWith(ToneMaker::samples)

    private fun loudness(s: ShortArray, from: Int = 0, to: Int = s.size) = sqrt((from until to).sumOf { s[it].toDouble() * s[it] } / (to - from)) / 32768

    /** Strength of one pitch (Goertzel). */
    private fun pitch(s: ShortArray, hz: Double): Double {
        var re = 0.0; var im = 0.0
        for (i in s.indices) { val a = 2 * PI * hz * i / ToneMaker.RATE; re += s[i] * cos(a); im += s[i] * sin(a) }
        return hypot(re, im) / s.size
    }

    @Test fun `every sound is short and complete`() {
        for ((tone, s) in all) {
            val ms = s.size * 1000 / ToneMaker.RATE
            assertEquals(ToneMaker.millis(tone), ms)
            assertTrue("$tone $ms ms", ms in 200..900)
            assertTrue("$tone loud enough", s.maxOf { abs(it.toInt()) } > 8000)
        }
    }

    @Test fun `sound begins at once`() {
        // 5 ms after the start there must be something to hear: silence at the start would be lost time.
        for ((tone, s) in all) assertTrue("$tone", loudness(s, 0, ToneMaker.RATE / 200) > 0.05)
    }

    @Test fun `no clicks`() {
        for ((tone, s) in all) {
            assertTrue("$tone start", abs(s.first().toInt()) < 700)
            assertTrue("$tone end", abs(s.last().toInt()) < 700)
        }
    }

    @Test fun `urgent sounds are louder than hints`() {
        val hints = listOf(Tone.NOTE, Tone.SIGHT, Tone.GO, Tone.SPEED, Tone.TILT).maxOf { loudness(all.getValue(it)) }
        for (t in listOf(Tone.CAUTION, Tone.BRAKE, Tone.PERSON)) assertTrue("$t", loudness(all.getValue(t)) > 2 * hints)
    }

    @Test fun `sounds can be told apart by pitch or length`() {
        val pitches = listOf(185.0, 392.0, 494.0, 523.0, 659.0, 784.0, 988.0, 1319.0, 1760.0, 2093.0, 2349.0)
        val main = all.mapValues { (_, s) -> pitches.maxBy { pitch(s, it) } }
        val keys = main.map { (t, p) -> p to ToneMaker.millis(t) / 100 }
        assertEquals("$main", keys.size, keys.toSet().size)
        assertEquals(2093.0, main[Tone.BRAKE]!!, 0.0)
        assertEquals(1319.0, main[Tone.CAUTION]!!, 0.0)
    }
}
