package com.adasmiles.drive.link

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.Sending
import com.adasmiles.contracts.Settings
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** When the phone in the holder sends, and what the phone on the dashboard says about it. */
@RunWith(AndroidJUnit4::class)
class SecondPhoneLinkTest {
    private val air = Air()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val settings = MutableStateFlow(Settings(secondPhone = true))
    private val pro = MutableStateFlow(ProStatus(ProKind.PASS))
    private val drive = MutableStateFlow(DriveState())
    private fun seconds() = System.nanoTime() * 1e-9
    private val holder = SecondPhoneLink(air.holder, settings, pro, drive, scope, Message.Hello(LinkFormat.VERSION, "ADAS Miles", "1.0"), ::seconds)
    private val dashboard = SecondPhoneLink(
        air.dashboard, MutableStateFlow(Settings()), MutableStateFlow(ProStatus(ProKind.FREE)), MutableStateFlow(DriveState()), scope, Message.Hello(LinkFormat.VERSION, "ADAS Miles", "1.0"), ::seconds,
    )

    private fun until(what: String, seconds: Double = 5.0, done: () -> Boolean) {
        val end = seconds() + seconds
        while (!done()) { if (seconds() > end) throw AssertionError("never: $what; ${holder.sending.value}, ${dashboard.receiving.value}"); Thread.sleep(1) }
    }
    private fun never(what: String, bad: () -> Boolean) = repeat(200) { assertFalse(what, bad()); Thread.sleep(1) }

    private fun phase(p: DrivePhase, speed: Float? = null) { drive.value = DriveState(p, speed?.let { Reading(seconds(), speed = it) }) }
    private val shown get() = (dashboard.receiving.value as? Receiving.Connected)?.moment

    @After fun end() { dashboard.disconnect(); settings.value = Settings(); until("closed") { !air.listening() }; scope.cancel() }

    @Test fun `only a wanted link with Pro, Bluetooth and a running drive opens the door`() {
        assertEquals("off by default", false, Settings().secondPhone)
        until("wanted") { holder.sending.value == Sending.Waiting }
        never("no drive") { air.listening() }
        phase(DrivePhase.DRIVING, 10f)
        until("a drive") { air.listening() }
        settings.value = Settings()
        until("switched off") { !air.listening() && holder.sending.value == Sending.Off }
        never("stays off") { air.listening() }
        settings.value = Settings(secondPhone = true)
        until("on again") { air.listening() && holder.sending.value == Sending.Waiting }
        pro.value = ProStatus(ProKind.FREE)
        until("without Pro") { !air.listening() && holder.sending.value == Sending.Off }
        pro.value = ProStatus(ProKind.TRIAL)
        until("with Pro") { air.listening() }
        air.holder.ready.value = false
        until("no Bluetooth") { !air.listening() }
        never("not without it") { air.listening() }
        air.holder.ready.value = true
        until("Bluetooth") { air.listening() }
        phase(DrivePhase.STOPPING)
        until("the drive ends") { !air.listening() }
        for (p in listOf(DrivePhase.STARTING, DrivePhase.DEMO)) {
            phase(p)
            until("$p") { air.listening() }
            phase(DrivePhase.IDLE)
            until("nothing after $p") { !air.listening() }
        }
    }

    @Test fun `a drive from the start to the end on the other phone`() {
        assertEquals(Receiving.Idle, dashboard.receiving.value)
        dashboard.connect("Holder")
        assertEquals(Receiving.Connecting, dashboard.receiving.value)
        phase(DrivePhase.STARTING)
        until("there, nothing known", 3.0) { shown != null }
        assertEquals(null, shown!!.speed)
        until("the name") { holder.sending.value == Sending.Connected("Dashboard") }
        phase(DrivePhase.DRIVING, 20f)
        until("the speed") { shown?.speed == 20f }
        assertEquals("one connection from starting to driving", 1, air.cables.size)
        phase(DrivePhase.STOPPING)
        until("the end", 1.0) { dashboard.receiving.value == Receiving.Ended }
        phase(DrivePhase.IDLE)
        until("ready for the next") { holder.sending.value == Sending.Waiting }
        phase(DrivePhase.DRIVING, 7f)
        until("the next drive", 9.0) { shown?.speed == 7f }
        dashboard.disconnect()
        assertEquals(Receiving.Idle, dashboard.receiving.value)
        until("alone again") { holder.sending.value == Sending.Waiting && air.listening() }
    }

    @Test fun `the demo is marked, and a drive right after it is a new one`() {
        phase(DrivePhase.DEMO, 20f)
        dashboard.connect("Holder")
        until("the demo", 3.0) { shown?.demo == true }
        phase(DrivePhase.DRIVING, 9f)
        until("the drive", 5.0) { shown?.speed == 9f }
        assertFalse(shown!!.demo)
        assertEquals("the time of a demo has nothing to do with that of a drive", 2, air.cables.size)
    }

    @Test fun `switching it off is a lost connection, not the end of the drive`() {
        phase(DrivePhase.DRIVING, 20f)
        dashboard.connect("Holder")
        until("there", 3.0) { shown != null }
        settings.value = Settings()
        until("lost", 1.5) { shown == null }
        assertEquals(Receiving.Lost, dashboard.receiving.value)
    }

    @Test fun `a critical warning comes with the reading it was found in`() {
        phase(DrivePhase.DRIVING, 20f)
        dashboard.connect("Holder")
        until("there", 3.0) { shown != null }
        val crash = Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 5, 0)
        val t = seconds()
        holder.critical(Reading(t, speed = 19f, alert = crash.copy(track = 9)))
        until("the warning") { shown?.alert == crash }
        assertTrue("${seconds() - t}", seconds() - t < 0.09)
        assertEquals(19f, shown!!.speed)
        drive.value = DriveState()
        until("the drive is over") { dashboard.receiving.value == Receiving.Ended }
        holder.critical(Reading(seconds(), alert = crash))
        never("nothing after the end") { shown != null }
    }

    @Test fun `an old address is forgotten when another phone is chosen`() {
        dashboard.connect("Holder")
        dashboard.connect("")
        assertEquals(Receiving.Idle, dashboard.receiving.value)
        phase(DrivePhase.DRIVING, 20f)
        never("nobody calls") { air.cables.isNotEmpty() }
    }
}
