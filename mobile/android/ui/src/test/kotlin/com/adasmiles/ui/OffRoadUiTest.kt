package com.adasmiles.ui

import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.GroundKind
import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.RecorderState
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.contracts.WayBack
import com.adasmiles.contracts.WayBackState
import com.adasmiles.contracts.WayPicture
import com.adasmiles.ui.drive.DriveScale
import com.adasmiles.ui.drive.DriveUi
import com.adasmiles.ui.drive.DriveUiMaker
import com.adasmiles.ui.drive.Message
import com.adasmiles.ui.offroad.GroundMark
import com.adasmiles.ui.offroad.Line
import com.adasmiles.ui.offroad.OffRoadUi
import com.adasmiles.ui.offroad.OffRoadUiMaker
import com.adasmiles.ui.offroad.RingChoice
import com.adasmiles.ui.offroad.WayLayout
import com.adasmiles.ui.offroad.WayNote
import com.adasmiles.ui.offroad.WayUi
import com.adasmiles.ui.offroad.homeward
import com.adasmiles.ui.offroad.layout
import com.adasmiles.ui.offroad.marks
import com.adasmiles.ui.offroad.place
import com.adasmiles.ui.offroad.unwind
import com.adasmiles.ui.sample.OffRoadSamples
import com.adasmiles.ui.sample.Samples
import java.util.Locale
import java.util.TimeZone
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

/** What the off-road screen shows, and above all what it keeps to itself. */
@RunWith(AndroidJUnit4::class)
@Config(sdk = [37])
class OffRoadUiTest {
    private val format = Format(Locale.GERMANY)
    private val settings = OffRoadSamples.settings.copy(tiltSideLimit = 25, tiltNoseLimit = 30)
    private val out = OffRoadSamples.forward
    private val back = OffRoadSamples.back

    @Before fun here() = TimeZone.setDefault(TimeZone.getTimeZone(Samples.ZONE))

    private fun ui(o: OffRoad?, message: Message? = null, maker: OffRoadUiMaker = OffRoadUiMaker(), now: Long = Samples.NOW, drive: DriveUi = DriveUi(message = message)) = maker.make(o, drive, settings, format, now)
    private fun note(o: OffRoad) = (ui(o).line as? Line.Way)?.note
    private fun text(x: Any?) = x.toString().replace('\u00A0', ' ')

    // Tilt

    @Test fun theLimitWarnsWithTheNumberThatIsShown() {
        val maker = OffRoadUiMaker()
        fun side(x: Float) = ui(out.copy(side = x), maker = maker).side.run { degrees to over }
        assertEquals(24 to false, side(24.4f))
        assertEquals(25 to true, side(24.8f))
        assertEquals("a bump does not end it", 24 to true, side(24.1f))
        assertEquals(23 to false, side(23.0f))
        assertEquals(24 to false, side(24.2f))
        assertEquals("to the left as well", 31 to true, side(-31.2f))
    }

    @Test fun everyLeanHasItsOwnLimit() {
        val u = ui(out.copy(side = 27f, nose = -27f))
        assertEquals(listOf(true, false), listOf(u.side.over, u.nose.over))
        assertEquals("the sign stays for the picture", -27f, u.nose.angle!!, 0f)
        assertEquals("the steeper of both decides about the ground", 25, u.steep)
    }

    @Test fun theNumberDoesNotFlickerBetweenTwo() {
        val maker = OffRoadUiMaker()
        val shown = (0 until 60).map { ui(out.copy(side = 11.5f + if (it % 2 == 0) 0.15f else -0.15f), maker = maker).side.degrees }
        assertEquals(1, shown.toSet().size)
    }

    @Test fun nothingIsInventedWhereNothingIsKnown() {
        for (u in listOf(ui(null), ui(OffRoad()), ui(OffRoad(side = Float.NaN, nose = Float.NaN, heading = Float.NaN, speed = Float.NaN, altitude = Float.NaN, climbed = Float.NaN, placeSigma = Float.NaN)))) {
            assertEquals(listOf(null, null, false, false), listOf(u.side.degrees, u.nose.degrees, u.side.over, u.nose.over))
            assertEquals(List(7) { null }, listOf(u.speed, u.height, u.climbed, u.heading, u.sunset, u.lightLeft, u.circle))
            assertEquals(listOf(null, null, null, false), listOf(u.way.length, u.way.arrow, u.way.left, u.way.estimated))
            assertFalse(u.recorder.on || u.sees || u.way.recorded)
        }
    }

    // Numbers

    @Test fun valuesAreWrittenAsPeopleReadThem() {
        val u = ui(back)
        assertEquals(listOf("312 m", "+46 m", "230", "17:45", "40"), listOf(u.height, u.climbed, u.heading, u.sunset, u.lightLeft).map(::text))
        assertEquals(9, u.speed)
        assertNull("the time of the sunset says enough", ui(out).lightLeft)
        assertNull("it is dark already", ui(out.copy(sunset = Samples.NOW - 60_000)).lightLeft)
        assertEquals("-12 m", text(ui(out.copy(climbed = -12f)).climbed))
        assertEquals("north is 0", 0, ui(out.copy(heading = 359f)).heading)
        assertEquals("the normal speed steps in", 31, ui(out.copy(speed = null), drive = DriveUi(speed = 31)).speed)
    }

    @Test fun theRecorderTellsWhetherItRuns() {
        fun r(mode: RecorderMode) = ui(out.copy(recorder = RecorderState(mode, 1523))).recorder
        assertEquals("25:23", r(RecorderMode.RUNNING).time)
        assertEquals(setOf(RecorderMode.RUNNING, RecorderMode.PAUSED_HOT), RecorderMode.entries.filter { r(it).on }.toSet())
    }

    // Way back

    @Test fun theArrowNeedsAPlaceThatCanBeBelieved() {
        assertEquals(24f, ui(back).way.arrow)
        assertNull("nobody asked", ui(back.copy(way = back.way.copy(goingBack = false, state = WayBackState.FORWARD))).way.arrow)
        for (place in listOf(PlaceSource.LOST, PlaceSource.NONE)) assertNull(ui(back.copy(place = place)).way.arrow)
        for (state in listOf(WayBackState.UNSURE, WayBackState.ARRIVED, WayBackState.EMPTY)) assertNull(ui(back.copy(way = back.way.copy(state = state))).way.arrow)
        assertNull(ui(back.copy(way = back.way.copy(arrow = Float.NaN))).way.arrow)
    }

    @Test fun aRoughPlaceGivesAnOutlineAndTheWayIsRecordedAllTheSame() {
        val rough = ui(back.copy(place = PlaceSource.ROUGH, placeSigma = 40f))
        assertEquals(listOf(24f, true, true, 40f, null), rough.run { listOf(way.arrow, way.weak, way.estimated, circle, line) })
        assertNull("it is recorded, so nobody says that it is not", note(out.copy(place = PlaceSource.ROUGH)))
        assertEquals(WayNote.NO_PLACE, note(out.copy(place = PlaceSource.NONE)))
    }

    @Test fun anArrowThatStaysAwayIsExplained() {
        val w = back.way
        assertNull("all is well", note(back))
        assertEquals(WayNote.UNSURE, note(back.copy(way = w.copy(arrow = null))))
        assertEquals(WayNote.UNSURE, note(back.copy(way = w.copy(state = WayBackState.UNSURE, arrow = null))))
        assertEquals(WayNote.UNSURE, note(back.copy(place = PlaceSource.NONE)))
        assertEquals(WayNote.LOST, note(back.copy(place = PlaceSource.LOST)))
        assertEquals(WayNote.STARTING, note(back.copy(place = PlaceSource.STARTING, way = w.copy(arrow = null))))
        assertEquals("there is none to go back on", WayNote.EMPTY, note(back.copy(way = WayBack(goingBack = true))))
        assertNull("arrived needs none", note(back.copy(way = w.copy(state = WayBackState.ARRIVED, arrow = null))))
    }

    @Test fun theArrowTurnsPaleWhenTheCameraStaysBlind() {
        val maker = OffRoadUiMaker()
        val blind = back.copy(place = PlaceSource.COASTING)
        fun weak(o: OffRoad, seconds: Int) = ui(o, maker = maker, now = Samples.NOW + seconds * 1000).way.weak
        assertEquals(listOf(false, false, true), listOf(0, 1, 2).map { weak(blind, it) })
        assertFalse("it sees again", weak(back, 3))
        assertFalse("and counts anew", weak(blind, 4))
        assertEquals(WayNote.COASTING, note(blind))
    }

    @Test fun besideTheWayItSaysWhereTheWayIs() {
        fun line(aside: Float) = ui(back.copy(way = back.way.copy(state = WayBackState.BESIDE, aside = aside))).line as Line.Way
        assertEquals("35 m, right", line(34f).let { "${text(it.aside)}, ${if (it.right) "right" else "left"}" })
        assertEquals("60 m, left", line(-61f).let { "${text(it.aside)}, ${if (it.right) "right" else "left"}" })
        assertNotNull("the arrow leads to the line", ui(back.copy(way = back.way.copy(state = WayBackState.BESIDE))).way.arrow)
        assertNull("no bend of a way that is not under the wheels", ui(back.copy(way = back.way.copy(state = WayBackState.BESIDE))).way.bend)
    }

    @Test fun theNextBendHasASideAndADistance() {
        assertEquals(false to "80 m", ui(back).way.bend!!.let { it.right to text(it.distance) })
        assertEquals(true, ui(back.copy(way = back.way.copy(bend = 30f))).way.bend!!.right)
        assertNull(ui(back.copy(way = back.way.copy(bendIn = null))).way.bend)
    }

    @Test fun aGuessedPlaceIsCalledOne() {
        assertEquals(false to null, ui(out).run { way.estimated to circle })
        assertEquals(true to 6f, ui(back).run { way.estimated to circle })
        assertNull("nobody knows how far off", ui(back.copy(place = PlaceSource.LOST)).circle)
    }

    // One line

    @Test fun trafficComesBeforeTheWay() {
        val lost = back.copy(place = PlaceSource.LOST)
        val close = Message.Caution(AlertKind.TOO_CLOSE)
        assertEquals(Line.Traffic(close), ui(lost, close).line)
        assertEquals("the large alarm lies above everything", WayNote.LOST, (ui(lost, Message.Critical(AlertKind.PERSON_AHEAD)).line as Line.Way).note)
        val broken = Message.Trouble(Problem.CAMERA_FAILED)
        assertEquals("on the way back the arrow matters more", WayNote.LOST, (ui(lost, broken).line as Line.Way).note)
        assertEquals(Line.Traffic(broken), ui(out.copy(place = PlaceSource.LOST), broken).line)
        assertEquals("a hint waits", WayNote.LOST, (ui(out.copy(place = PlaceSource.LOST), Message.Learning(0.4f)).line as Line.Way).note)
        assertEquals(Line.Traffic(Message.Learning(0.4f)), ui(out, Message.Learning(0.4f)).line)
        assertNull(ui(out).line)
    }

    @Test fun whoGetsNoArrowKeepsTheDrawing() {
        val s = DriveScale.of(412.dp, 892.dp)
        val arrow = ui(back).way
        val none = ui(back.copy(way = back.way.copy(state = WayBackState.UNSURE, arrow = null))).way
        fun tall(w: WayUi, height: Int) = s.layout(w, 380.dp, height.dp, beside = true)
        assertEquals(WayLayout.BESIDE to WayLayout.BESIDE, tall(arrow, 180) to tall(none, 180))
        assertEquals("with the band of text, standing", WayLayout.NONE to WayLayout.BESIDE, tall(arrow, 100) to tall(none, 100))
        assertEquals("and where not even two lines fit", WayLayout.LINE, tall(none, 50))
        val lying = DriveScale.of(892.dp, 412.dp)
        fun wide(w: WayUi, height: Int) = lying.layout(w, 270.dp, height.dp, beside = false)
        assertEquals(WayLayout.BELOW to WayLayout.BELOW, wide(arrow, 300) to wide(none, 300))
        assertEquals("standing", WayLayout.NONE to WayLayout.BESIDE, wide(arrow, 190) to wide(none, 190))
    }

    /** Silence on the way back looks like "all clear". The way may take the line, but never the sign that nobody is warned. */
    @Test fun theWayNeverHidesThatNobodyIsWarned() {
        fun u(o: OffRoad, vararg problems: Problem, sight: Sight = Sight.GOOD, rest: Double? = null): OffRoadUi {
            val s = OffRoadSamples.drive(o).run { copy(problems = problems.toSet(), restAfterS = rest, reading = reading!!.copy(sight = sight, sightReason = SightReason.COVERED)) }
            return ui(o, drive = DriveUiMaker().make(s, settings, ProStatus(ProKind.SUBSCRIBED), Samples.golf, format, offRoad = true))
        }
        val lost = back.copy(place = PlaceSource.LOST)
        for (p in listOf(Problem.NO_CAMERA_PERMISSION, Problem.CAMERA_FAILED, Problem.CAMERA_BUSY, Problem.MODEL_FAILED, Problem.TOO_HOT, Problem.SOUND_OFF)) {
            assertEquals("$p", WayNote.LOST to true, u(lost, p).run { (line as Line.Way).note to silent })
            assertEquals("the line says it itself", Line.Traffic(Message.Trouble(p)) to false, u(out, p).run { line to silent })
        }
        assertEquals("blind on the way back", true, u(lost, sight = Sight.BLIND).silent)
        assertEquals("and without any place", WayNote.NO_PLACE to true, u(out.copy(place = PlaceSource.NONE), sight = Sight.BLIND).run { (line as Line.Way).note to silent })
        assertEquals("blind is said where the line is free", false, u(out, sight = Sight.BLIND).silent)
        assertEquals("another trouble does not say it", true, u(out, Problem.LOCATION_OFF, sight = Sight.BLIND).silent)
        assertEquals("nor does a break", true, u(out, Problem.SOUND_OFF, rest = 7200.0).silent)
        assertEquals("these still warn", false, u(lost, Problem.LOCATION_OFF, Problem.STORAGE_FULL, sight = Sight.REDUCED).silent)
    }

    // Drawing

    private fun straight(n: Int, step: Float = 10f) = WayPicture(1, null, 0f, 0f, 0f, FloatArray(n) { it * step }, FloatArray(n), FloatArray(n), BooleanArray(n), BooleanArray(n))

    @Test fun aheadIsUpAndRightIsRight() {
        val c = Offset(100f, 100f)
        fun near(x: Float, y: Float, o: Offset) = assertEquals(0f, (o - Offset(x, y)).getDistance(), 0.01f)
        near(100f, 80f, place(10f, 0f, 0f, c, 2f))
        near(120f, 100f, place(0f, 10f, 0f, c, 2f))
        // The car has turned right by a quarter: what was ahead of it lies on the left now.
        near(80f, 100f, place(10f, 0f, 90f, c, 2f))
        near(100f, 80f, place(0f, 10f, 90f, c, 2f))
    }

    @Test fun thePartStillToGoEndsAtTheCar() {
        assertEquals(listOf(0, 4, 4, 10), listOf(0f, 31f, 40f, 9999f).map { homeward(straight(11), it).last() })
        assertEquals(0, homeward(straight(0), 10f).size)
    }

    @Test fun aDetourIsNotPartOfTheWayHome() {
        // From 30 m on out to 50 and back again, then on.
        val x = floatArrayOf(0f, 10f, 20f, 30f, 40f, 50f, 40f, 30f, 30f, 30f)
        val y = floatArrayOf(0f, 0f, 0f, 0f, 0f, 0f, 0f, 0f, 10f, 20f)
        val n = x.size
        val w = WayPicture(1, null, 0f, 0f, 0f, x, y, FloatArray(n), BooleanArray(n), BooleanArray(n), home = BooleanArray(n) { it < 3 || it > 6 })
        assertEquals(listOf(0, 1, 2, 7, 8, 9), homeward(w, 50f).toList())
        assertEquals("metres count without the detour", listOf(0, 1, 2, 7, 8), homeward(w, 40f).toList())
    }

    @Test fun theRingHoldsAShortWayAndTheSurroundingsOfALongOne() {
        assertEquals(50f, RingChoice().of(straight(3), back = false))
        assertEquals(200f, RingChoice().of(straight(14), back = false))
        assertEquals(1000f, RingChoice().of(straight(900), back = false))
        assertEquals("the next bends matter on the way back", 200f, RingChoice().of(straight(900), back = true))
        assertEquals("round in yards", 91.44f, RingChoice().of(straight(8), back = false, unit = 0.9144f), 0.01f)
        val ring = RingChoice()
        ring.of(straight(12), back = false)
        assertEquals("not back and forth at the border", 200f, ring.of(straight(10), back = false))
        assertEquals(100f, ring.of(straight(8), back = false))
    }

    @Test fun theArrowTakesTheShortWayRound() {
        assertEquals(370f, unwind(350f, 10f), 0.001f)
        assertEquals(-10f, unwind(10f, 350f), 0.001f)
        assertEquals(725f, unwind(719f, 5f), 0.001f)
        assertEquals(33f, unwind(33f, Float.NaN), 0f)
    }

    // Ground

    @Test fun groundThatNobodySawIsNeverFree() {
        fun marks(kind: Int, steep: Int = 255, hidden: Int = 0) = GroundPicture(1, 1, 0.2f, byteArrayOf(kind.toByte()), byteArrayOf(steep.toByte()), byteArrayOf(hidden.toByte())).marks(25).single()
        assertNull(marks(255))
        assertNull(marks(GroundKind.SKY.ordinal))
        assertEquals("the edge hides it, whatever was guessed", GroundMark.HIDDEN, marks(GroundKind.EASY.ordinal, hidden = 1))
        assertEquals(GroundMark.EASY, marks(GroundKind.EASY.ordinal, steep = 24))
        assertEquals(GroundMark.STEEP, marks(GroundKind.EASY.ordinal, steep = 25))
        assertEquals("soft stays soft on a slope", GroundMark.SOFT, marks(GroundKind.SOFT.ordinal, steep = 40))
        assertEquals("a picture that does not fit is not drawn", 0, GroundPicture(40, 50, 0.2f, ByteArray(9), ByteArray(9), ByteArray(9)).marks(25).size)
    }
}
