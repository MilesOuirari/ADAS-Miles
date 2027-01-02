package com.adasmiles.ui

import android.content.Context
import android.content.res.Configuration
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.coordinates
import com.adasmiles.ui.accident.isStarted
import com.adasmiles.ui.accident.missing
import com.adasmiles.ui.accident.unfinished
import com.adasmiles.ui.cars.Learned
import com.adasmiles.ui.cars.learnedOf
import com.adasmiles.ui.design.Palette
import com.adasmiles.ui.drive.DriveViewModel
import com.adasmiles.ui.home.HomeHint
import com.adasmiles.ui.home.homeHints
import com.adasmiles.ui.offroad.withCameraOnly
import com.adasmiles.ui.offroad.withOffRoad
import com.adasmiles.ui.sample.Samples
import com.adasmiles.ui.settings.Licences
import com.adasmiles.ui.trips.Days
import com.adasmiles.ui.trips.LogbookPreview
import com.adasmiles.ui.trips.Period
import com.adasmiles.ui.trips.ReplayViewModel
import com.adasmiles.ui.trips.RouteTrack
import com.adasmiles.ui.trips.TripFilter
import com.adasmiles.ui.trips.TripSum
import com.adasmiles.ui.trips.axis
import com.adasmiles.ui.trips.daysOf
import com.adasmiles.ui.trips.monthsOf
import com.adasmiles.ui.trips.niceStep
import com.adasmiles.ui.welcome.Step
import com.adasmiles.ui.welcome.TERMS_VERSION
import com.adasmiles.ui.welcome.stepsFor
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.YearMonth
import java.time.ZoneId
import java.util.Locale
import kotlin.math.hypot
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

/** Decisions of the screens that need no screen. */
@RunWith(AndroidJUnit4::class)
@Config(sdk = [37])
class RulesTest {
    private val zone = ZoneId.of(Samples.ZONE)
    private fun millis(y: Int, m: Int, d: Int, h: Int) = LocalDateTime.of(y, m, d, h, 0).atZone(zone).toInstant().toEpochMilli()
    private val accepted = Settings(onboardingDone = true, acceptedTermsVersion = TERMS_VERSION)

    // First start

    @Test fun nothingOpensWithoutTheSafetyNotice() {
        assertEquals(Stage.WELCOME, stageOf(Settings(), DrivePhase.IDLE))
        assertEquals("not finished", Stage.WELCOME, stageOf(accepted.copy(onboardingDone = false), DrivePhase.IDLE))
        assertEquals("text has changed", Stage.WELCOME, stageOf(accepted.copy(acceptedTermsVersion = TERMS_VERSION - 1), DrivePhase.IDLE))
        assertEquals(Stage.APP, stageOf(accepted, DrivePhase.IDLE))
    }

    @Test fun aRunningDriveComesFirst() {
        for (phase in DrivePhase.entries.filter { it != DrivePhase.IDLE }) assertEquals(Stage.DRIVE, stageOf(Settings(), phase))
    }

    @Test fun aDriveFromOutsideNeedsTheNoticeToo() {
        assertFalse(mayDrive(Settings()))
        assertFalse(mayDrive(accepted.copy(onboardingDone = false)))
        assertFalse(mayDrive(accepted.copy(acceptedTermsVersion = TERMS_VERSION - 1)))
        assertTrue(mayDrive(accepted))
    }

    @Test fun onlyMissingPermissionsAreAskedFor() {
        val all = AppPermission.entries.associateWith { Grant.GRANTED }
        assertEquals(Step.entries.toList(), stepsFor(newcomer = true, accepted = false, grants = emptyMap()))
        assertEquals(Step.entries - setOf(Step.CAMERA, Step.LOCATION, Step.NOTIFICATIONS), stepsFor(newcomer = true, accepted = false, grants = all))
        assertTrue(Step.LOCATION in stepsFor(newcomer = true, accepted = false, grants = all + (AppPermission.LOCATION to Grant.BLOCKED)))
        assertEquals("whoever knows the app only sees the new notice", listOf(Step.SAFETY), stepsFor(newcomer = false, accepted = false, grants = emptyMap()))
    }

    // Look

    @Test fun onTheRoadTheSunDecides() {
        fun drive(lat: Double?, demo: Boolean = false) = DriveState(DrivePhase.DRIVING, Reading(0.0, demo = demo, latitude = lat, longitude = 7.1))
        val noon = millis(2026, 6, 21, 13)
        val midnight = millis(2026, 6, 21, 1)
        assertFalse(isNight(Look.AUTO, phone = true, drive(50.7), noon))
        assertTrue(isNight(Look.AUTO, phone = false, drive(50.7), midnight))
        assertTrue("without a place the phone decides", isNight(Look.AUTO, phone = true, drive(null), noon))
        assertTrue("the demo is somewhere else", isNight(Look.AUTO, phone = true, drive(50.7, demo = true), noon))
        assertTrue(isNight(Look.NIGHT, phone = false, drive(50.7), noon))
        assertFalse(isNight(Look.DAY, phone = true, drive(50.7), midnight))
    }

    private fun contrast(a: Color, b: Color): Float { val x = a.luminance() + 0.05f; val y = b.luminance() + 0.05f; return maxOf(x, y) / minOf(x, y) }

    @Test fun everyTextCanBeRead() {
        for (p in listOf(Palette.Night, Palette.Day)) for (ground in listOf(p.skyTop, p.skyLow, p.panel, p.panelHigh)) {
            for (ink in listOf(p.ink, p.quiet)) assertTrue("driving text ${contrast(ink, ground)}", contrast(ink, ground) >= 7f)
            for (ink in listOf(p.faint, p.accentInk, p.cautionInk, p.alarmInk)) assertTrue("text ${contrast(ink, ground)}", contrast(ink, ground) >= 4.5f)
            assertTrue("outline ${contrast(p.outline, ground)}", contrast(p.outline, ground) >= 3f)
        }
        for (p in listOf(Palette.Night, Palette.Day)) {
            assertTrue(contrast(p.onAccent, p.accent) >= 4.5f)
            assertTrue(contrast(p.onCaution, p.caution) >= 7f)
            assertTrue(contrast(p.onAlarm, p.alarm) >= 7f)
        }
    }

    // Off-road

    /** Without motion sensors there is no tilt and no way back: the two never run together. */
    @Test fun offRoadAndCameraOnlySwitchEachOtherOff() {
        val s = Samples.settings
        fun Settings.both() = offRoad to cameraOnly
        assertEquals(true to false, s.withCameraOnly(true).withOffRoad(true).both())
        assertEquals(false to true, s.withOffRoad(true).withCameraOnly(true).both())
        assertEquals("switching off changes nothing else", false to true, s.withCameraOnly(true).withOffRoad(false).both())
        assertEquals(true to false, s.withOffRoad(true).withCameraOnly(false).both())
        assertEquals(false to false, s.both())
    }

    // Home

    @Test fun hintsStartWithWhatMattersMost() {
        val trial = ProStatus(ProKind.TRIAL, 2)
        val all = homeHints(Problem.entries.toSet(), CarProfile(), trial, openTrips = 4, usesLogbook = true, max = 99)
        assertEquals(HomeHint.ALLOW_CAMERA, all.first())
        assertFalse("switched off and not allowed at once would be one hint too many", HomeHint.LOCATION_OFF in all)
        assertEquals(3, homeHints(Problem.entries.toSet(), CarProfile(), trial, 4, true).size)
        assertEquals(emptyList<HomeHint>(), homeHints(emptySet(), Samples.golf, ProStatus(ProKind.TRIAL, 11), openTrips = 4, usesLogbook = false))
        assertEquals(listOf(HomeHint.TRIAL_ENDS), homeHints(emptySet(), Samples.golf, trial, 0, false))
        assertEquals(listOf(HomeHint.STORAGE_FULL), homeHints(setOf(Problem.STORAGE_FULL), Samples.golf, ProStatus(ProKind.FREE), 0, false))
        assertEquals("the networks matter more than the recording", listOf(HomeHint.NETWORKS_MISSING), homeHints(setOf(Problem.STORAGE_FULL, Problem.NETWORKS_MISSING), Samples.golf, ProStatus(ProKind.FREE), 0, false))
        val duringADrive = setOf(Problem.TOO_HOT, Problem.NO_GYROSCOPE, Problem.CAMERA_FAILED, Problem.CAMERA_BUSY, Problem.MODEL_FAILED, Problem.SOUND_OFF)
        assertEquals("only a drive finds them out, and says so itself", emptyList<HomeHint>(), homeHints(duringADrive, Samples.golf, ProStatus(ProKind.FREE), 0, false))
        // The car that a drive has made by itself, also after it was used and refuelled.
        val unknown = CarProfile(id = 3, name = "Mein Auto", odometerKm = 120.0, pricePerUnit = 1.69, learnedFactor = 1.1)
        fun asked(car: CarProfile) = HomeHint.SET_UP_CAR in homeHints(emptySet(), car, ProStatus(ProKind.FREE), 0, false)
        assertTrue(asked(unknown))
        assertFalse(asked(unknown.copy(massKg = 1290.0)))
        assertFalse(asked(unknown.copy(plate = "K-AM 1420")))
        assertEquals("the free version is not a problem", emptyList<HomeHint>(), homeHints(emptySet(), Samples.golf, ProStatus(ProKind.FREE), 0, false))
    }

    @Test fun placesAreOfferedByHowOftenTheyWereReached() {
        val places = DriveViewModel.frequentPlaces(Samples.trips + Samples.commute.copy(id = 99, demo = true, endPlace = "Nowhere"))
        assertEquals("Köln, Deutz", places.first())
        assertTrue(places.size <= 4)
        assertFalse("Nowhere" in places)
    }

    // Trips

    @Test fun aTripBelongsToTheMonthInWhichItBegan() {
        val late = Samples.commute.copy(id = 1, startMillis = millis(2026, 11, 30, 23), endMillis = millis(2026, 12, 1, 1))
        val next = late.copy(id = 2, startMillis = millis(2026, 12, 1, 0))
        // The same moment is still November for somebody who drove in New York.
        val abroad = next.copy(id = 3, zoneId = "America/New_York")
        val months = monthsOf(listOf(late, abroad, next))
        assertEquals(listOf(YearMonth.of(2026, 12), YearMonth.of(2026, 11)), months.map { it.month })
        assertEquals(listOf(listOf(2L), listOf(3L, 1L)), months.map { m -> m.trips.map { it.id } })
    }

    @Test fun theDemoNeverCounts() {
        val a = Samples.commute
        val sum = TripSum.of(listOf(a, a.copy(id = 77, demo = true)))
        assertEquals(1, sum.trips)
        assertEquals(a.totals.distanceM, sum.metres, 1e-6)
        assertEquals(a.totals.energy / a.totals.distanceM * 100_000, sum.per100Km!!, 1e-6)
        assertNull("too short to say anything", TripSum(1, 900.0, 200.0, 0.2, 0.1).per100Km)
    }

    @Test fun theFilterKeepsWhatFits() {
        val business = monthsOf(Samples.trips, TripFilter(TripPurpose.BUSINESS)).flatMap { it.trips }
        assertTrue(business.isNotEmpty() && business.all { it.purpose == TripPurpose.BUSINESS })
        assertEquals(emptyList<Any>(), monthsOf(Samples.trips, TripFilter(carId = 4711)))
    }

    @Test fun periodsIncludeTheirLastDay() {
        val today = LocalDate.of(2026, 3, 29)
        assertEquals(Days(LocalDate.of(2026, 3, 1), today), daysOf(Period.THIS_MONTH, today))
        assertEquals(Days(LocalDate.of(2026, 2, 1), LocalDate.of(2026, 2, 28)), daysOf(Period.LAST_MONTH, today))
        assertEquals(Days(LocalDate.of(2025, 1, 1), LocalDate.of(2025, 12, 31)), daysOf(Period.LAST_YEAR, today))
        // This day has only 23 hours.
        val d = Days(today, today)
        assertEquals(23 * 3_600_000L - 1, d.toMillis(zone) - d.fromMillis(zone))
    }

    @Test fun thePreviewNamesWhatIsMissing() {
        val a = Samples.commute.copy(endPlace = "")
        val p = LogbookPreview.of(
            listOf(
                a.copy(purpose = TripPurpose.BUSINESS, business = BusinessDetails("Firma", "Termin", "")), a.copy(purpose = TripPurpose.BUSINESS, business = BusinessDetails("Firma", "", "")),
                a.copy(purpose = TripPurpose.BUSINESS, business = BusinessDetails("", "Termin", "")), a.copy(purpose = TripPurpose.OPEN), a,
            ),
        )
        assertEquals(5, p.trips)
        assertEquals(2, p.incomplete)
        assertEquals(1, p.open)
        assertEquals(3 * a.totals.distanceM, p.businessM, 1e-6)
        assertEquals(a.totals.distanceM, p.commuteM, 1e-6)
    }

    @Test fun learningIsNamedOnlyWhenThereWasSome() {
        assertEquals(Learned.NOTHING, learnedOf(CarProfile()))
        assertEquals(Learned.SAME, learnedOf(CarProfile(learnedFactor = 1.01)))
        assertEquals(Learned.MORE, learnedOf(CarProfile(learnedFactor = 1.08)))
        assertEquals(Learned.LESS, learnedOf(CarProfile(learnedFactor = 0.94)))
    }

    // Diagrams and replay

    @Test fun axesHaveRoundValuesAroundTheData() {
        assertEquals(listOf(0.0, 50.0, 100.0, 150.0), axis(0.0, 128.0, 3))
        val a = axis(44.0, 78.0, 3)
        assertTrue(a.first() <= 44 && a.last() >= 78)
        assertEquals(2.5, niceStep(10.0, 4), 1e-9)
        assertEquals("no data", 1.0, niceStep(0.0, 4), 1e-9)
        assertTrue(axis(5.0, 5.0, 3).size >= 2)
    }

    @Test fun theRouteHasTheSizeOfTheTrip() {
        val track = RouteTrack.of(Samples.replay, Samples.points)!!
        val way = track.points.zipWithNext { a, b -> hypot(b.x - a.x, b.y - a.y) }.sum()
        assertEquals(Samples.commute.totals.distanceM, way.toDouble(), 0.03 * Samples.commute.totals.distanceM)
        val hidden = object : Replay by Samples.replay { override fun reading(seconds: Double) = Samples.replay.reading(seconds)?.copy(latitude = null, longitude = null) }
        assertNull("no places were stored", RouteTrack.of(hidden, Samples.points))
    }

    @Test fun theNextWarningIsReachedStepByStep() {
        val moments = Samples.replay.moments
        val first = ReplayViewModel.momentAfter(moments, 0.0)!!
        val second = ReplayViewModel.momentAfter(moments, first.seconds - ReplayViewModel.LEAD_IN)!!
        assertEquals(moments.sortedBy { it.seconds }.take(2), listOf(first, second))
        assertNull(ReplayViewModel.momentAfter(moments, Samples.replay.length))
    }

    // After an accident

    @Test fun theReportNamesWhatTheInsurerWillAskFor() {
        val empty = AccidentReport(1, 0, Samples.ZONE)
        assertEquals(emptyList<AccidentStep>(), AccidentStep.entries.filter { empty.isStarted(it) })
        assertEquals(AccidentStep.entries - AccidentStep.SUMMARY, AccidentStep.entries.filter { Samples.accident.isStarted(it) })
        assertEquals(emptyList<Int>(), AccidentStep.entries.flatMap { Samples.accident.missing(it) })
        assertEquals(listOf(R.string.accident_place, R.string.accident_missing_injured), empty.missing(AccidentStep.INJURED))
        assertEquals("the position says enough", listOf(R.string.accident_missing_injured), empty.copy(lat = 50.0, lon = 7.0).missing(AccidentStep.INJURED))
        assertEquals("nobody was injured is an answer", emptyList<Int>(), empty.copy(place = "Köln", injured = false).missing(AccidentStep.INJURED))
        assertEquals(listOf(R.string.accident_plate, R.string.accident_name, R.string.accident_insurer), empty.missing(AccidentStep.OTHERS))
        val second = Samples.accident.copy(other = Samples.accident.other + OtherParty(name = "Eva", plate = "K-X 1"))
        assertEquals("everybody counts", listOf(R.string.accident_insurer), second.missing(AccidentStep.OTHERS))
        assertEquals("witnesses are not always there", emptyList<Int>(), empty.missing(AccidentStep.WITNESSES))
        assertTrue("no is an answer too", empty.copy(injured = false).isStarted(AccidentStep.INJURED))
        assertFalse("an empty form is nobody", empty.copy(other = listOf(OtherParty())).isStarted(AccidentStep.OTHERS))
    }

    @Test fun onlyAFreshReportIsContinued() {
        fun report(id: Long, hoursAgo: Int, vararg done: AccidentStep) = AccidentReport(id, Samples.NOW - hoursAgo * 3_600_000L, Samples.ZONE, done = done.toSet())
        assertEquals(2L, unfinished(listOf(report(1, 5), report(2, 1), report(3, 30)), Samples.NOW)?.id)
        assertEquals("shared is finished", 1L, unfinished(listOf(report(1, 5), report(2, 1, AccidentStep.SUMMARY)), Samples.NOW)?.id)
        assertNull(unfinished(listOf(report(1, 13), report(2, -2)), Samples.NOW))
    }

    @Test fun aPositionCanBeReadOutInEveryLanguage() {
        assertEquals("N 47.72345°, E 10.31234°", AccidentReport(1, 0, "", lat = 47.723451, lon = 10.312339).coordinates)
        assertEquals("S 33.90000°, W 0.50000°", AccidentReport(1, 0, "", lat = -33.9, lon = -0.5).coordinates)
        assertNull(AccidentReport(1, 0, "", lat = 47.0).coordinates)
    }

    // Texts

    @Test fun everyPartNamesItsLicenceAndEveryLicenceHasItsText() {
        val l = Licences.parse(ApplicationProvider.getApplicationContext<Context>().resources.openRawResource(R.raw.licences).bufferedReader().use { it.readText() })
        assertTrue(l.parts.size >= 4)
        for (p in l.parts) assertTrue(p.name, p.licence.isNotBlank() && p.source.isNotBlank())
        assertTrue(l.texts.values.all { it.length > 200 })
        val own = l.parts.map { it.licence }.filterNot { it.startsWith("Android Software") }
        for (x in own) assertTrue("no text for $x", l.texts.keys.any { it.contains(x, ignoreCase = true) || x.contains(it, ignoreCase = true) })
    }

    /** Prices only ever come from the store, and both languages say the same with the same values. */
    @Test fun textsFitTogether() {
        val base = ApplicationProvider.getApplicationContext<Context>()
        fun texts(tag: String) = base.createConfigurationContext(Configuration(base.resources.configuration).apply { setLocale(Locale.forLanguageTag(tag)) }).resources
        val en = texts("en")
        val de = texts("de")
        val places = Regex("%\\d\\\$[sd]|%d|%s")
        for (f in R.string::class.java.fields) {
            val id = f.getInt(null)
            val a = en.getString(id)
            val b = de.getString(id)
            assertEquals(f.name, places.findAll(a).map { it.value }.sorted().toList(), places.findAll(b).map { it.value }.sorted().toList())
            for (x in listOf(a, b)) assertFalse("${f.name}: $x", Regex("\\d\\s?€|€\\s?\\d").containsMatchIn(x))
        }
        for (r in listOf(en, de)) assertEquals(8, r.getStringArray(R.array.compass_points).toSet().size)
    }
}
