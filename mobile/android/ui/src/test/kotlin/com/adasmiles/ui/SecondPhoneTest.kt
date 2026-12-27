package com.adasmiles.ui

import android.graphics.Bitmap
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.click
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isRoot
import androidx.compose.ui.test.junit4.v2.createEmptyComposeRule
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performTouchInput
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.Sending
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.SharedMoment
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.ui.drive.DriveUiMaker
import com.adasmiles.ui.drive.Message
import com.adasmiles.ui.link.make
import com.adasmiles.ui.sample.FakeApp
import com.adasmiles.ui.sample.Samples
import java.util.Locale
import kotlin.math.abs
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Two phones: setting them up, and what the one on the dashboard shows. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [37])
class SecondPhoneTest {
    @get:Rule val rule = createEmptyComposeRule()

    private inner class Use(val stage: TestStage, val app: FakeApp, val act: Steps = Steps(rule, app)) {
        private fun count(text: String, part: Boolean) = rule.onAllNodes(hasText(text, substring = part) or hasContentDescription(text, substring = part)).fetchSemanticsNodes().size
        fun shows(text: String, part: Boolean = false) = assertTrue("\"$text\" is not shown", count(text, part) > 0)
        fun hides(text: String, part: Boolean = false) = assertEquals("\"$text\" is shown", 0, count(text, part))
        fun page() { act.tap("Einstellungen"); act.tap("Zweites Handy") }
        fun receives(state: Receiving) { app.link.receiving.value = state; rule.waitForIdle() }
        fun settled(change: () -> Unit) { change(); rule.waitForIdle() }
        fun touch() { rule.onAllNodes(isRoot())[0].performTouchInput { click(center) }; rule.waitForIdle() }
    }

    private fun use(app: FakeApp, device: Device = Device.Tall, test: Use.() -> Unit) = TestStage(app, device).use { rule.waitForIdle(); Use(it, app).test() }

    private val pixel = PairedDevice("Pixel 9", "00:11:22:33:44:77", true)
    private val galaxy = PairedDevice("Galaxy S21", "00:11:22:33:44:88", true)
    private val moment = SharedMoment(speed = 118 / 3.6f, limit = Limit.Kmh(120, false), headway = 1.8f, leadReliable = true, calibrated = true)
    private val crash = Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 1, 0)

    // The phone in the holder

    @Test fun sendingIsOffAndAsksForBluetoothFirst() = use(FakeApp(grants = AppPermission.entries.associateWith { Grant.ASKABLE })) {
        assertFalse(app.settings.settings.value.secondPhone)
        page()
        shows("Bluetooth ist noch nicht erlaubt")
        shows("Direkt per Bluetooth, nur während einer Fahrt")
        assertTrue(app.system.calls.isEmpty())
        act.tap("An ein zweites Handy senden")
        assertTrue(app.settings.settings.value.secondPhone)
        assertEquals("the system is asked in the same moment", listOf("request BLUETOOTH"), app.system.calls)
        settled { app.system.grants.value = AppPermission.entries.associateWith { Grant.GRANTED }; app.link.sending.value = Sending.Waiting }
        hides("Bluetooth ist noch nicht erlaubt")
        shows("Beginnt mit der nächsten Fahrt")
        act.tap("An ein zweites Handy senden")
        assertFalse(app.settings.settings.value.secondPhone)
        assertEquals("nothing to ask when it is switched off", 1, app.system.calls.size)
    }

    @Test fun switchingOffAsksForNothing() = use(FakeApp(settings = Samples.settings.copy(secondPhone = true), grants = AppPermission.entries.associateWith { Grant.ASKABLE })) {
        page()
        act.tap("An ein zweites Handy senden")
        settled { assertFalse(app.settings.settings.value.secondPhone) }
        assertEquals(emptyList<String>(), app.system.calls)
    }

    @Test fun whatIsMissingIsOneTapAway() = use(FakeApp(grants = AppPermission.entries.associateWith { Grant.BLOCKED })) {
        page()
        act.tap("Handy-Einstellungen öffnen")
        assertEquals("open APP", app.system.calls.last())
        settled { app.system.grants.value = AppPermission.entries.associateWith { Grant.GRANTED }; app.link.bluetooth.value = false }
        shows("Bluetooth ist aus")
        act.tap("Bluetooth öffnen")
        assertEquals("open BLUETOOTH", app.system.calls.last())
        settled { app.link.bluetooth.value = true }
        hides("Bluetooth ist aus")
    }

    @Test fun withoutProAPhoneCanStillShowButNotSend() = use(FakeApp(pro = ProStatus(ProKind.FREE), phones = listOf(pixel))) {
        page()
        hides("An ein zweites Handy senden")
        shows("Kostenlos und Pro vergleichen")
        act.tap("Pixel 9")
        assertEquals("connect ${pixel.address}", app.link.calls.last())
    }

    /** Laid down alone, the phone sees nothing; the help says how it can. */
    @Test fun theHelpDuringADriveLeadsHere() = use(FakeApp(Samples.driving.copy(reading = Samples.following.copy(speed = 0f)), Samples.settings.copy(secondPhone = true))) {
        settled { app.link.sending.value = Sending.Waiting }
        act.tap("Head-up")
        act.tap("Mit einem zweiten Handy")
        shows("Wartet auf das zweite Handy")
        hides("Dieses Handy zeigt das Head-up-Display")
        settled { app.link.sending.value = Sending.Connected("Pixel 9") }
        shows("Verbunden mit Pixel 9")
        settled { app.link.sending.value = Sending.Connected("") }
        shows("Verbunden")
        settled { app.drive.state.value = Samples.with(AlertKind.CLOSING_IN, AlertLevel.CRITICAL) }
        shows("BREMSEN!")
        stage.back()
        settled { app.drive.state.value = Samples.driving }
        shows("Ansicht")
    }

    // The phone on the dashboard

    @Test fun phonesComeFirstAndTheLastOneOnTop() = use(FakeApp(settings = Samples.settings.copy(holderPhone = galaxy.address.lowercase()), phones = listOf(pixel, galaxy))) {
        page()
        shows("Zuletzt gewählt")
        hides("Kopfhörer")
        fun top(name: String) = rule.onNode(hasText(name) and hasClickAction()).fetchSemanticsNode().positionInRoot.y
        assertTrue(top("Galaxy S21") < top("Pixel 9"))
        act.tap("Alle gekoppelten Geräte zeigen")
        shows("Kopfhörer")
        hides("Alle gekoppelten Geräte zeigen")
        // Paired with the phone's own settings meanwhile, or Bluetooth switched off.
        settled { app.link.bluetooth.value = false }
        hides("Pixel 9")
        shows("Hier erscheinen Handys, die mit diesem gekoppelt sind.")
    }

    @Test fun theDashboardShowsWhatTheHolderSees() = use(FakeApp(settings = Samples.settings.copy(headUpFlipped = false, miles = true, headUpBrightness = 0.9f), phones = listOf(pixel))) {
        page()
        act.tap("Pixel 9")
        assertEquals(pixel.address, app.settings.settings.value.holderPhone)
        assertEquals(listOf("connect ${pixel.address}"), app.link.calls)
        assertEquals(0.9f, app.system.light)
        assertTrue(app.system.screenOn)
        shows("Verbindung wird aufgebaut")
        hides("Einstellungen")
        receives(Receiving.Connected(moment))
        // The unit of the other phone, because both show the same number.
        shows("118 km/h")
        shows("Tempolimit 120")
        shows("1,8\u00A0s")
        receives(Receiving.Connected(moment.copy(alert = crash)))
        shows("BREMSEN!")
        hides("118 km/h")
        receives(Receiving.Connected(moment.copy(miles = true)))
        shows("73 mph")
        touch()
        shows("Zweites Handy")
        assertEquals("disconnect", app.link.calls.last())
        assertNull(app.system.light)
        assertFalse(app.system.screenOn)
    }

    /** Unlike a phone that lies flat and has only its own camera: that one sees the ceiling. */
    @Test fun whatTheCameraInTheHolderCannotSeeIsSaid() = use(FakeApp(phones = listOf(pixel))) {
        page()
        act.tap("Pixel 9")
        receives(Receiving.Connected(moment.copy(sight = Sight.BLIND, headway = null)))
        shows("Kamera sieht nichts")
        shows("Tempolimit 120")
        receives(Receiving.Connected(moment.copy(calibrated = false)))
        shows("Kamera lernt noch")
    }

    @Test fun theSpeedStaysWhereItIs() {
        for (device in listOf(Device.Tall, Device.Wide)) use(FakeApp(phones = listOf(pixel)), device) {
            page()
            act.tap("Pixel 9")
            val places = listOf(moment, moment.copy(headway = null), moment.copy(limit = Limit.Unknown), moment.copy(alert = Alert(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 0)), moment.copy(sight = Sight.BLIND, headway = null, demo = true)).map {
                receives(Receiving.Connected(it))
                rule.onNode(hasContentDescription("118 km/h"), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
            }
            assertEquals("${device.name}: $places", 1, places.toSet().size)
        }
    }

    /** The driver looks for a lost connection in the windscreen; everything else is read on the phone. */
    @Test fun onlyWhatTheDriverLooksForIsMirrored() {
        fun picture(state: Receiving, flipped: Boolean): Bitmap {
            var b: Bitmap? = null
            use(FakeApp(settings = Samples.settings.copy(headUpFlipped = flipped), phones = listOf(pixel))) {
                page()
                act.tap("Pixel 9")
                receives(state)
                b = rule.onRoot().captureToImage().asAndroidBitmap()
            }
            return b!!
        }
        fun upsideDown(state: Receiving): Boolean {
            val a = picture(state, false)
            val b = picture(state, true)
            var turned = 0L
            var same = 0L
            for (y in 0 until a.height step 3) for (x in 0 until a.width step 3) {
                fun light(p: Bitmap, row: Int) = (p.getPixel(x, row) shr 8) and 255
                turned += abs(light(a, y) - light(b, a.height - 1 - y))
                same += abs(light(a, y) - light(b, y))
            }
            return turned < same
        }
        assertTrue(upsideDown(Receiving.Connected(moment)))
        assertTrue(upsideDown(Receiving.Lost))
        for (state in listOf(Receiving.Connecting, Receiving.Ended, Receiving.WrongVersion("X"))) assertFalse("$state", upsideDown(state))
    }

    @Test fun withoutConnectionNothingOldIsLeft() = use(FakeApp(phones = listOf(pixel))) {
        page()
        act.tap("Pixel 9")
        receives(Receiving.Connected(moment.copy(alert = crash)))
        shows("BREMSEN!")
        for ((state, words) in listOf(
            Receiving.Lost to "Keine Verbindung", Receiving.Ended to "Fahrt beendet", Receiving.WrongVersion("ADAS Miles 9.1") to "Aktualisiere die App auf beiden Handys", Receiving.Connecting to "Verbindung wird aufgebaut",
        )) {
            receives(Receiving.Connected(moment))
            shows("118 km/h")
            receives(state)
            shows(words)
            hides("118", part = true)
            hides("Tempolimit", part = true)
            hides("BREMSEN!")
        }
        receives(Receiving.WrongVersion("ADAS Miles 9.1"))
        shows("Auf dem anderen läuft ADAS Miles 9.1.")
        receives(Receiving.WrongVersion(""))
        hides("Auf dem anderen läuft", part = true)
        app.link.bluetooth.value = false
        receives(Receiving.Connecting)
        shows("Bluetooth ist aus")
    }

    @Test fun aForgottenPhoneMayGoDark() = use(FakeApp(phones = listOf(pixel))) {
        page()
        act.tap("Pixel 9")
        receives(Receiving.Connected(moment))
        act.later(3_600_000)
        assertTrue("lit as long as something is shown", app.system.screenOn)
        receives(Receiving.Lost)
        act.later(590_000)
        assertTrue(app.system.screenOn)
        act.later(20_000)
        assertFalse(app.system.screenOn)
        receives(Receiving.Connected(moment))
        assertTrue(app.system.screenOn)
    }

    /** Another app is opened, or the process ends meanwhile. */
    @Test fun outOfSightItLetsTheOtherPhoneGo() = use(FakeApp(phones = listOf(pixel))) {
        page()
        act.tap("Pixel 9")
        receives(Receiving.Connected(moment))
        stage.endProcess()
        rule.waitForIdle()
        assertEquals(listOf("connect ${pixel.address}", "disconnect", "connect ${pixel.address}"), app.link.calls)
        hides("118 km/h")
        shows("Verbindung wird aufgebaut")
    }

    // From what arrives to what is shown

    private val format = Format(Locale.GERMANY, miles = false, currency = "EUR", hours24 = true)
    private fun shown(m: SharedMoment, own: Settings = Settings()) = DriveUiMaker().make(m, own, format)

    @Test fun theHolderDecidesWhatIsTooFast() {
        val fast = moment.copy(speed = 128 / 3.6f)
        assertTrue(shown(fast.copy(speedMarginKmh = 5), Settings(speedMarginKmh = 20)).tooFast)
        assertFalse(shown(fast.copy(speedMarginKmh = 20), Settings(speedMarginKmh = 5)).tooFast)
    }

    @Test fun theVehicleAheadNeedsAReliableDistance() {
        assertEquals("1,8\u00A0s", shown(moment).gap?.time.toString())
        assertEquals("60\u00A0m", shown(moment).gap?.distance.toString())
        assertNull(shown(moment.copy(leadReliable = false)).gap)
        assertNull(shown(moment.copy(headway = null)).gap)
        assertNull(shown(moment.copy(speed = null)).gap)
        assertTrue(shown(moment.copy(headway = 0.7f)).gap!!.close)
    }

    @Test fun whatIsMissingOverThereIsSaid() {
        assertNull(shown(moment).message)
        assertEquals(Message.PoorSight(Sight.BLIND, SightReason.GLARE), shown(moment.copy(sight = Sight.BLIND, sightReason = SightReason.GLARE)).message)
        assertEquals(Message.Trouble(Problem.CAMERA_FAILED), shown(moment.copy(problems = setOf(Problem.CAMERA_FAILED))).message)
        assertEquals(Message.Learning(0f), shown(moment.copy(calibrated = false)).message)
        assertEquals(Message.Rest, shown(moment.copy(rest = true)).message)
        assertEquals(Message.Waiting, shown(moment.copy(waiting = true, sight = Sight.BLIND)).message)
        assertEquals(Message.Critical(AlertKind.CLOSING_IN), shown(moment.copy(alert = crash, rest = true)).message)
        assertTrue(shown(moment.copy(demo = true)).demo)
        assertNull("nothing known", shown(SharedMoment()).speed)
    }

    /** Both screens show the same: made from the state itself and from what is left of it after the way. */
    @Test fun bothPhonesAgree() {
        for (state in listOf(Samples.driving, Samples.with(AlertKind.TOO_CLOSE, AlertLevel.CAUTION), Samples.with(AlertKind.SPEEDING, AlertLevel.CAUTION, Samples.following.copy(speed = 142 / 3.6f)), Samples.with(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL))) {
            val r = state.reading!!
            val there = DriveUiMaker().make(state, Samples.settings, ProStatus(ProKind.TRIAL, 3), Samples.golf, format)
            val here = shown(SharedMoment(speed = r.speed, limit = r.limit, speedMarginKmh = Samples.settings.speedMarginKmh, alert = r.alert.copy(track = 0), headway = r.headway, leadReliable = r.leadReliable, calibrated = r.calibrated))
            assertEquals(listOf(there.speed, there.sign, there.message, there.gap?.time), listOf(here.speed, here.sign, here.message, here.gap?.time))
        }
    }
}
