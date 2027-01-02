package com.adasmiles.ui

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.ui.drive.DriveUiMaker
import com.adasmiles.ui.drive.Message
import com.adasmiles.ui.drive.calm
import com.adasmiles.ui.sample.Samples
import java.util.Locale
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

/** What the driver is told, and what is left out. */
@RunWith(AndroidJUnit4::class)
@Config(sdk = [37])
class DriveUiTest {
    private val pro = ProStatus(ProKind.SUBSCRIBED)
    private val format = Format(Locale.GERMANY)
    private val good = Samples.following

    private fun state(r: Reading?, problems: Set<Problem> = emptySet(), phase: DrivePhase = DrivePhase.DRIVING) = DriveState(phase, r, problems = problems)
    private fun ui(r: Reading?, maker: DriveUiMaker = DriveUiMaker(), status: ProStatus = pro) = maker.make(state(r), Samples.settings, status, Samples.golf, format)
    private fun message(r: Reading?, problems: Set<Problem> = emptySet(), phase: DrivePhase = DrivePhase.DRIVING) = DriveUiMaker.messageOf(state(r, problems, phase))
    private fun alert(kind: AlertKind, level: AlertLevel) = Alert(kind, level, 1, 1)

    @Test fun cameraOnlyShowsTheSpeedOfGpsBesideItsOwn() {
        val d = state(good.copy(speed = 20f)).copy(cameraOnly = true, gpsSpeed = 21f)
        val u = DriveUiMaker().make(d, Samples.settings, pro, Samples.golf, format)
        assertEquals(listOf(true, 72, 76), listOf(u.cameraOnly, u.speed, u.gpsSpeed))
        assertEquals(null, DriveUiMaker().make(d.copy(gpsSpeed = Float.NaN), Samples.settings, pro, Samples.golf, format).gpsSpeed)
    }

    @Test fun nothingToSayWhenAllIsWell() = assertNull(message(good))

    /** From the least to the most urgent: each one replaces all before it, although their causes are still there. */
    @Test fun theMostUrgentMessageWins() {
        val learning = good.copy(calibrated = false, calibration = 0.4f)
        assertEquals(Message.Learning(0.4f), message(learning))
        val dark = learning.copy(sight = Sight.REDUCED, sightReason = SightReason.DARK)
        assertEquals(Message.PoorSight(Sight.REDUCED, SightReason.DARK), message(dark))
        val moved = dark.copy(alert = alert(AlertKind.LEAD_MOVED, AlertLevel.INFO))
        assertEquals(Message.Info(AlertKind.LEAD_MOVED), message(moved))
        val broken = setOf(Problem.LOCATION_OFF, Problem.CAMERA_FAILED)
        assertEquals(Message.Trouble(Problem.CAMERA_FAILED), message(moved, broken))
        val close = dark.copy(alert = alert(AlertKind.TOO_CLOSE, AlertLevel.CAUTION))
        assertEquals(Message.Caution(AlertKind.TOO_CLOSE), message(close, broken))
        val crash = dark.copy(alert = alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL))
        assertEquals(Message.Critical(AlertKind.CLOSING_IN), message(crash, broken))
    }

    /** What lasts for the whole drive must not hide the break; what warns of traffic must. */
    @Test fun aBreakIsSuggestedBeforeWhatLasts() {
        fun rest(r: Reading, problems: Set<Problem> = emptySet()) = DriveUiMaker.messageOf(state(r, problems).copy(restAfterS = 7200.0))
        assertEquals(Message.Rest, rest(good.copy(sight = Sight.REDUCED, sightReason = SightReason.DARK), setOf(Problem.NO_GYROSCOPE)))
        assertEquals(Message.Caution(AlertKind.TOO_CLOSE), rest(good.copy(alert = alert(AlertKind.TOO_CLOSE, AlertLevel.CAUTION))))
    }

    /** Nothing is wrong, so nothing else is said. Only heat keeps the camera from coming back with the first metres. */
    @Test fun aWaitingDriveSaysThatItGoesOnByItself() {
        val still = good.copy(speed = 0f, sight = Sight.BLIND)
        fun waiting(r: Reading?, vararg problems: Problem) = DriveUiMaker.messageOf(state(r, problems.toSet()).copy(waiting = true))
        assertEquals(Message.Waiting, waiting(still))
        assertEquals(Message.Waiting, waiting(null, Problem.NO_GYROSCOPE))
        assertEquals(Message.Trouble(Problem.TOO_HOT), waiting(still, Problem.TOO_HOT))
        assertEquals("a warning always wins", Message.Critical(AlertKind.PERSON_AHEAD), waiting(still.copy(alert = alert(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL))))
        assertTrue(Message.Waiting.calm)
    }

    @Test fun aWarningThatNobodyHearsIsATrouble() {
        assertEquals(Message.Trouble(Problem.SOUND_OFF), message(good, setOf(Problem.SOUND_OFF, Problem.LOCATION_OFF)))
        assertEquals("without the camera there is nothing to hear", Message.Trouble(Problem.CAMERA_BUSY), message(good, setOf(Problem.SOUND_OFF, Problem.CAMERA_BUSY)))
    }

    @Test fun troubleIsSaidBeforeTheFirstReading() = assertEquals(Message.Trouble(Problem.NO_CAMERA_PERMISSION), message(null, setOf(Problem.NO_CAMERA_PERMISSION)))
    @Test fun theDemoNeedsNoCamera() = assertNull(message(good, setOf(Problem.NO_CAMERA_PERMISSION), DrivePhase.DEMO))
    @Test fun whatCanWaitIsNotSaidWhileDriving() = assertNull(message(good, setOf(Problem.NOTIFICATIONS_OFF)))

    /** A track has neither lanes nor signs. People and cars are there as well as on a road. */
    @Test fun offRoadNothingIsSaidAboutLanesAndLimits() {
        fun rough(kind: AlertKind, level: AlertLevel = AlertLevel.CAUTION) = DriveUiMaker().make(state(good.copy(speed = 40f, limit = Limit.Kmh(50, false), alert = alert(kind, level))), Samples.settings, pro, Samples.golf, format, offRoad = true)
        for (kind in listOf(AlertKind.LANE_DRIFT, AlertKind.SPEEDING)) assertEquals(listOf(null, null, false), rough(kind).run { listOf(message, sign, tooFast) })
        assertEquals(Message.Caution(AlertKind.TOO_CLOSE), rough(AlertKind.TOO_CLOSE).message)
        for (kind in listOf(AlertKind.CLOSING_IN, AlertKind.PERSON_AHEAD)) assertEquals(Message.Critical(kind), rough(kind, AlertLevel.CRITICAL).message)
    }

    @Test fun tooFastIsSaidBySignAndSpeedNotByWords() {
        val r = good.copy(speed = 140 / 3.6f, limit = Limit.Kmh(120, false), alert = alert(AlertKind.SPEEDING, AlertLevel.CAUTION))
        val x = ui(r)
        assertTrue(x.tooFast)
        assertNull(x.message)
    }

    @Test fun theSignDoesNotFlickerAtTheBorder() {
        val maker = DriveUiMaker()
        fun fast(kmh: Float) = ui(good.copy(speed = kmh / 3.6f, limit = Limit.Kmh(100, false)), maker).tooFast
        val margin = Samples.settings.speedMarginKmh
        assertFalse(fast(100f + margin - 0.5f))
        assertTrue(fast(100f + margin + 0.5f))
        assertTrue("stays while the speed only wobbles", fast(100f + margin - 1.5f))
        assertFalse(fast(100f + margin - 2.5f))
        assertFalse("needs the full margin again", fast(100f + margin - 0.5f))
    }

    /** The app cannot know whether the road is wet. */
    @Test fun aLimitForWetRoadsIsShownButDoesNotWarn() {
        val x = ui(good.copy(speed = 120 / 3.6f, limit = Limit.Kmh(80, true)))
        assertEquals(80, x.sign?.kmh)
        assertTrue(x.sign!!.wetOnly)
        assertFalse(x.tooFast)
    }

    @Test fun anUnknownLimitStaysEmptyAndAnEndedOneIsShown() {
        assertNull(ui(good.copy(limit = Limit.Unknown)).sign)
        assertNotNull(ui(good.copy(limit = Limit.None)).sign)
        assertNull(ui(good.copy(limit = Limit.None)).sign!!.kmh)
    }

    @Test fun aDistanceIsShownOnlyWhileItIsReliable() {
        assertEquals("60\u00A0m", ui(good.copy(leadDistance = 58f, leadReliable = true)).gap?.distance.toString())
        assertNull(ui(good.copy(leadDistance = 58f, leadReliable = false)).gap)
        assertNull(ui(good.copy(leadDistance = Float.NaN, leadReliable = true)).gap)
        assertNull(ui(good.copy(leadDistance = null, leadReliable = true)).gap)
    }

    @Test fun theTimeGapNeedsSpeed() {
        assertNotNull(ui(good.copy(speed = 20f, headway = 1.8f)).gap?.time)
        assertNull(ui(good.copy(speed = 2f, headway = 1.8f)).gap?.time)
        assertTrue(ui(good.copy(speed = 20f, headway = 0.7f)).gap!!.close)
        assertFalse(ui(good.copy(speed = 20f, headway = 1.2f)).gap!!.close)
    }

    @Test fun anUnknownSpeedStaysEmptyAndIsNotStanding() {
        val x = ui(good.copy(speed = null))
        assertNull(x.speed)
        assertFalse(x.standing)
        assertTrue(ui(good.copy(speed = 0.2f)).standing)
    }

    @Test fun withoutProTheSafetyFunctionsStay() {
        val free = ProStatus(ProKind.FREE)
        val x = ui(good.copy(alert = alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL)), status = free)
        assertNotNull(x.speed)
        assertNotNull(x.gap)
        assertEquals(Message.Critical(AlertKind.CLOSING_IN), x.message)
        assertNull(x.sign)
        assertNull(x.cost)
        assertNull(x.use)
        assertEquals(Message.Caution(AlertKind.PERSON_AHEAD), ui(good.copy(alert = alert(AlertKind.PERSON_AHEAD, AlertLevel.CAUTION)), status = free).message)
    }
}
