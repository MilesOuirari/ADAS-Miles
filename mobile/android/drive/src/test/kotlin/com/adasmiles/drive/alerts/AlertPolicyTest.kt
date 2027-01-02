package com.adasmiles.drive.alerts

import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.Settings
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AlertPolicyTest {
    private val s = Settings()
    private val policy = AlertPolicy()
    private fun next(kind: AlertKind, level: AlertLevel, serial: Long, t: Double, settings: Settings = s, call: Boolean = false) =
        policy.next(Alert(kind, level, serial, 0), settings, t) { call }

    @Test fun `each alert sounds once however often it is offered`() {
        assertEquals(Tone.CAUTION, next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 10.0)?.tone)
        repeat(100) { assertNull(next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 10.0 + it * 0.05)) }
        assertNotNull(next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 2, 20.0))
    }

    @Test fun `no alert, no sound`() {
        assertNull(next(AlertKind.NONE, AlertLevel.NONE, 0, 1.0))
        assertNull(next(AlertKind.NONE, AlertLevel.CRITICAL, 5, 1.0))
        assertNull(next(AlertKind.SPEEDING, AlertLevel.NONE, 6, 1.0))
    }

    @Test fun `critical interrupts, less urgent never does`() {
        assertEquals(Tone.CAUTION, next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 10.0)?.tone)
        assertEquals(Tone.BRAKE, next(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 2, 10.05)?.tone)
        assertNull("during the beeps", next(AlertKind.SPEEDING, AlertLevel.INFO, 3, 10.3))
        assertNull("and not afterwards either", next(AlertKind.SPEEDING, AlertLevel.INFO, 3, 15.0))
        assertNotNull(next(AlertKind.SPEEDING, AlertLevel.INFO, 4, 15.0))
    }

    @Test fun `an alert that becomes more urgent sounds again`() {
        assertEquals(Tone.CAUTION, next(AlertKind.CLOSING_IN, AlertLevel.CAUTION, 7, 10.0)?.tone)
        assertEquals(Tone.BRAKE, next(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 7, 10.1)?.tone)
        assertNull("calmer again", next(AlertKind.CLOSING_IN, AlertLevel.CAUTION, 7, 14.0))
        assertNull("no third time", next(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 7, 15.0))
    }

    @Test fun `settings are respected`() {
        assertNull(next(AlertKind.TOO_CLOSE, AlertLevel.CRITICAL, 1, 1.0, s.copy(sound = false, vibration = false)))
        val silent = next(AlertKind.TOO_CLOSE, AlertLevel.CRITICAL, 2, 2.0, s.copy(sound = false))!!
        assertNull(silent.tone); assertNotNull(silent.buzz)
        val still = next(AlertKind.TOO_CLOSE, AlertLevel.CRITICAL, 3, 5.0, s.copy(vibration = false))!!
        assertNotNull(still.tone); assertNull(still.buzz)
        assertEquals(0.25f, next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 4, 10.0, s.copy(volume = 0.5f))!!.volume, 1e-6f)
        assertEquals("an emergency stays audible", 0.5f, next(AlertKind.TOO_CLOSE, AlertLevel.CRITICAL, 5, 20.0, s.copy(volume = 0.1f))!!.volume, 1e-6f)
        val lowest = next(AlertKind.TOO_CLOSE, AlertLevel.CRITICAL, 6, 30.0, s.copy(volume = 0f))!!
        assertEquals("also at the very lowest", Tone.BRAKE to 0.5f, lowest.tone to lowest.volume)
        assertNull("the others are not", next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 7, 40.0, s.copy(volume = 0f))?.tone)
        assertNull("sound off is off", next(AlertKind.TOO_CLOSE, AlertLevel.CRITICAL, 8, 50.0, s.copy(volume = 0f, sound = false))?.tone)
    }

    @Test fun `hints stay out of phone calls, warnings do not`() {
        assertNull(next(AlertKind.LEAD_MOVED, AlertLevel.INFO, 1, 1.0, call = true)?.tone)
        assertEquals(Tone.CAUTION, next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 2, 5.0, call = true)?.tone)
    }

    @Test fun `a person sounds different from a car`() {
        assertEquals(Tone.PERSON, next(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, 1, 1.0)?.tone)
    }

    @Test fun `a new drive starts counting again`() {
        next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 1.0)
        policy.reset()
        assertNotNull(next(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 1.1))
    }

    @Test fun `the way from alert to sound is short`() {
        val times = mutableListOf<Long>()
        var asked = 0L
        val alerts = Alerts(object : Speaker {
            override fun open() = Unit
            override fun play(cue: Cue) { times += System.nanoTime() - asked }
            override fun inCall() = false
            override fun muted() = false
            override fun close() = Unit
        })
        alerts.open()
        for (i in 1L..2000) { asked = System.nanoTime(); alerts.offer(Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, i, 1), s, i * 10.0) }
        assertEquals(2000, times.size)
        val typical = times.sorted()[1000] / 1000.0
        println("alert to play(): median $typical µs")
        assertTrue("$typical µs", typical < 1000)
    }

    @Test fun `a hint is gentle, waits for no warning and stays out of phone calls`() {
        val policy = AlertPolicy()
        val s = Settings(volume = 0.5f)
        assertEquals(Cue(Tone.NOTE, longArrayOf(0, 60), AlertLevel.INFO, 0.25f), policy.hint(s, 1.0) { false })
        assertNull(policy.hint(s, 10.0) { true })
        assertNull(policy.hint(s.copy(sound = false), 10.0) { false })
        policy.next(Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 1, 1), s, 20.0) { false }
        assertNull(policy.hint(s, 20.1) { false })
        // And the warning itself is never held back by a hint.
        policy.hint(s, 40.0) { false }
        assertNotNull(policy.next(Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 2, 1), s, 40.01) { false })
    }

    @Test fun `the tone of the tilt limit`() {
        val policy = AlertPolicy()
        val s = Settings(volume = 0.5f)
        val shake = longArrayOf(0, 120, 80, 120)
        assertEquals(Cue(Tone.TILT, shake, AlertLevel.INFO, 0.25f), policy.tilt(s, 1.0) { false })
        assertTrue(policy.busy(1.1))
        assertNotNull("a warning does not wait for it", policy.next(Alert(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 1), s, 1.1) { false })
        assertEquals("a phone call is not disturbed, but the hand feels it", Cue(null, shake, AlertLevel.INFO, 0.25f), policy.tilt(s, 10.0) { true })
        assertEquals(Cue(null, shake, AlertLevel.INFO, 0.25f), policy.tilt(s.copy(sound = false), 20.0) { false })
        assertNull(policy.tilt(s.copy(sound = false, vibration = false), 30.0) { false })
    }
}
