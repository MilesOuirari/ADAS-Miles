package com.adasmiles.ui

import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.hasScrollAction
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.ComposeTestRule
import androidx.compose.ui.test.junit4.v2.createEmptyComposeRule
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.onLast
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipeUp
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.EdgeSpot
import com.adasmiles.contracts.LightColour
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.RecorderState
import com.adasmiles.contracts.RoadUser
import com.adasmiles.contracts.SeenLight
import com.adasmiles.contracts.SeenRoadUser
import com.adasmiles.contracts.Sending
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.SharedMoment
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.contracts.SolidBox
import com.adasmiles.contracts.Spot
import com.adasmiles.contracts.ViewMode
import com.adasmiles.contracts.WayBack
import com.adasmiles.contracts.WayBackState
import com.adasmiles.ui.sample.FakeApp
import com.adasmiles.ui.sample.FakeOffRoad
import com.adasmiles.ui.sample.OffRoadSamples
import com.adasmiles.ui.sample.Samples
import com.github.takahirom.roborazzi.ExperimentalRoborazziApi
import com.github.takahirom.roborazzi.RoborazziOptions
import com.github.takahirom.roborazzi.RoborazziTaskType
import com.github.takahirom.roborazzi.captureScreenRoboImage
import java.io.File
import kotlinx.coroutines.awaitCancellation
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.ParameterizedRobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** One picture: which page in which state, and how to get there. */
class Shot(val name: String, val device: Device, val app: () -> FakeApp, val driving: Boolean = false, val pip: Boolean = false, val moment: String = "drive", val steps: Steps.() -> Unit = {}) {
    override fun toString() = "$name-${device.name}"
}

class Steps(private val rule: ComposeTestRule, val app: FakeApp) {
    private fun find(what: String) = rule.onAllNodes((hasText(what) or hasContentDescription(what)) and hasClickAction())
    fun tap(what: String, last: Boolean = false) { (if (last) find(what).onLast() else find(what).onFirst()).let { n -> runCatching { n.performScrollTo() }; n.performClick() }; rule.waitForIdle() }
    /** Scrolls to it without touching it. */
    fun show(what: String) { find(what).onFirst().performScrollTo(); rule.waitForIdle() }
    fun down(times: Int = 1) { repeat(times) { rule.onAllNodes(hasScrollAction()).onLast().performTouchInput { swipeUp(startY = height * 0.9f, endY = height * 0.12f, durationMillis = 900) } }; rule.waitForIdle() }
    fun type(text: String) { rule.onAllNodes(hasSetTextAction()).onFirst().performTextInput(text); rule.waitForIdle() }
    /** Trips are read from the disk in the background: the slider may come a moment later. */
    fun slide(what: String, share: Float) { rule.waitUntil(10_000) { rule.onAllNodes(hasContentDescription(what)).fetchSemanticsNodes().isNotEmpty() }; rule.onNodeWithContentDescription(what).performSemanticsAction(SemanticsActions.SetProgress) { it(share) }; rule.waitForIdle() }
    fun later(ms: Long) { rule.mainClock.advanceTimeBy(ms); rule.waitForIdle() }
}

/**
 * Opens every page in every kind of window and checks the rules that need no eyes. With -Pscreens=<folder> the
 * pictures are kept, for the judgement that does.
 */
@OptIn(ExperimentalRoborazziApi::class)
@RunWith(ParameterizedRobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [37])
class ScreensTest(private val shot: Shot) {
    @get:Rule val rule = createEmptyComposeRule()

    @After fun calm() { moment = "drive" }

    @Test fun looksRight() {
        moment = shot.moment
        val app = shot.app()
        if ("notnight" in shot.device.qualifiers) app.settings.settings.value = app.settings.settings.value.copy(look = Look.DAY)
        TestStage(app, shot.device, shot.pip).use { stage ->
            rule.waitForIdle()
            Steps(rule, stage.app).apply(shot.steps)
            rule.waitForIdle()
            System.getProperty("miles.screens")?.let { captureScreenRoboImage(File(it, "$shot.png").path, RoborazziOptions(taskType = RoborazziTaskType.Record)) }
            val faults = LayoutRules.check(rule, touchDp = if (shot.driving) 72f else 48f, smallestTextSp = if (shot.pip) 11f else if (shot.driving) 14f else 12f)
            assertEquals("", faults.joinToString("\n"))
        }
    }

    companion object {
        private fun app(state: DriveState = DriveState(), settings: Settings = Samples.settings, pro: ProStatus = ProStatus(ProKind.TRIAL, 11)) =
            FakeApp(state, settings, pro, views = StillViews)
        private val newcomer = { FakeApp(settings = Settings(), cars = emptyList(), trips = emptyList(), views = StillViews, grants = AppPermission.entries.associateWith { Grant.ASKABLE }) }
        private val free = ProStatus(ProKind.FREE)
        private val standing = Samples.driving.copy(reading = Samples.following.copy(speed = 0f, leadDistance = 6f, headway = null, limit = Limit.Kmh(50, false)), energyNow = 0.8)
        private val waits = Samples.driving.copy(reading = Samples.following.copy(speed = 0f, sight = Sight.BLIND, leadDistance = null, leadReliable = false, headway = null, roadUsers = emptyList()), energyNow = null, waiting = true)
        private val near = Samples.following.copy(leadDistance = 15f, leadRelativeSpeed = -9f, headway = 0.5f)
        private val seen = listOf(
            // What lies over camera.jpg: the first is surely seen from behind, the second probably, the third only as a flat box.
            SeenRoadUser(1, RoadUser.CAR, 41f, -0.4f, -1f, reliable = true, inPath = true, left = 0.354f, top = 0.45f, rightEdge = 0.442f, bottom = 0.535f, heading = 0f, headingSure = true, solid = solid(19.5f, 2.54f)),
            SeenRoadUser(2, RoadUser.CAR, 68f, 3.2f, 2f, reliable = true, inPath = false, left = 0.513f, top = 0.462f, rightEdge = 0.56f, bottom = 0.51f, heading = 0f, solid = solid(33f, -1.56f)),
            SeenRoadUser(3, RoadUser.CAR, 11f, -5.8f, 3f, reliable = false, inPath = false, left = 0f, top = 0.455f, rightEdge = 0.137f, bottom = 0.6f),
        )
        private val lights = listOf(SeenLight(0.60f, 0.30f, 0.613f, 0.345f, LightColour.RED, ours = true, sure = true), SeenLight(0.30f, 0.34f, 0.31f, 0.375f, LightColour.GREEN, ours = false, sure = false))
        private val rightEdge = listOf(6f, 8f, 11f, 15f, 21f, 30f, 45f).map { x -> EdgeSpot(spot(x, -5.2f, 0f), if (x < 30) 0.9f else 0.4f, open = x == 15f) }

        /** A place on the road or above it in camera.jpg: lens 1.22 m high, looking straight ahead. */
        private fun spot(x: Float, y: Float, z: Float) = Spot(0.5f - 0.782f * y / x, 0.47f + 1.041f * (1.22f - z) / x)
        private fun solid(x: Float, y: Float) = SolidBox(
            listOf(0f, 1.5f).flatMap { z -> listOf(spot(x, y + 0.9f, z), spot(x, y - 0.9f, z), spot(x + 4.4f, y - 0.9f, z), spot(x + 4.4f, y + 0.9f, z)) },
            listOf(spot(x + 4.4f, y, 0f), spot(x + 7.4f, y, 0f)),
        )

        private val arrived = SharedMoment(speed = 118 / 3.6f, limit = Limit.Kmh(120, false), headway = 1.8f, leadReliable = true, calibrated = true)
        private fun twoPhones(flipped: Boolean = false) = FakeApp(
            settings = Samples.settings.copy(secondPhone = true, headUpFlipped = flipped), views = StillViews, phones = listOf(PairedDevice("Pixel 9", "00:11:22:33:44:77", true), PairedDevice("Galaxy S21", "00:11:22:33:44:88", true)),
        ).apply { link.sending.value = Sending.Waiting }

        private fun drives() = buildList {
            for (l in listOf(Device.Tall, Device.Wide, Device.DayEnglish, Device.DayWide, Device.Small, Device.SmallWide, Device.Tablet, Device.Arabic)) add(Shot("drive", l, { app(Samples.driving) }, driving = true))
            for (l in listOf(Device.Tall, Device.Wide, Device.Small, Device.SmallWide, Device.Tablet)) add(Shot("critical", l, { app(Samples.with(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, near)) }, driving = true, moment = "critical"))
            add(Shot("person", Device.DayEnglish, { app(Samples.with(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, Samples.following.copy(speed = 47 / 3.6f, limit = Limit.Kmh(50, false), leadDistance = null, leadReliable = false, headway = null))) }, driving = true, moment = "person"))
            for (l in listOf(Device.Tall, Device.Wide, Device.SmallWide)) add(Shot("caution", l, { app(Samples.with(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, Samples.following.copy(leadDistance = 19f, headway = 0.6f))) }, driving = true, moment = "caution"))
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("toofast", l, { app(Samples.with(AlertKind.SPEEDING, AlertLevel.CAUTION, Samples.following.copy(speed = 142 / 3.6f))) }, driving = true))
            for (l in listOf(Device.Tall, Device.Wide)) add(
                Shot("learning", l, { app(Samples.driving.copy(reading = Samples.following.copy(calibration = 0.4f, calibrated = false, leadDistance = null, leadReliable = false, headway = null, limit = Limit.Unknown, roadUsers = emptyList()))) }, driving = true),
            )
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("sight", l, { app(Samples.driving.copy(reading = Samples.following.copy(sight = Sight.REDUCED, sightReason = SightReason.GLARE, leadReliable = false, limit = Limit.None))) }, driving = true))
            add(Shot("trouble", Device.Tall, { app(Samples.driving.copy(reading = Samples.following.copy(speed = null, gpsOk = false, roadUsers = emptyList(), leadDistance = null, leadReliable = false, limit = Limit.Unknown), problems = setOf(Problem.LOCATION_OFF))) }, driving = true))
            for (l in listOf(Device.Tall, Device.Wide, Device.DayEnglish, Device.Large, Device.Small, Device.SmallWide, Device.Tablet)) add(Shot("waiting", l, { app(waits) }, driving = true))
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("hidden", l, { app(Samples.driving, Samples.settings.copy(incidentVideo = true)) }, driving = true) { later(9000) })
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("incident", l, { app(standing, Samples.settings.copy(incidentVideo = true)) }, driving = true))
            add(Shot("free", Device.Tall, { app(Samples.driving, pro = free) }, driving = true))
            add(Shot("free", Device.Wide, { app(Samples.driving, pro = free) }, driving = true))
            add(Shot("demo", Device.Tall, { app(Samples.driving.copy(phase = DrivePhase.DEMO, reading = Samples.following.copy(demo = true))) }, driving = true))
            add(Shot("top", Device.Tall, { app(Samples.driving, Samples.settings.copy(view = ViewMode.TOP)) }, driving = true))
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("camera", l, { app(Samples.driving.copy(reading = Samples.following.copy(roadUsers = seen, lights = lights, rightEdge = rightEdge)), Samples.settings.copy(view = ViewMode.CAMERA, showDiagnostics = l == Device.Tall)) }, driving = true))
            for (l in listOf(Device.Tall, Device.Wide, Device.Small, Device.SmallWide, Device.Large)) {
                add(Shot("cameraonly", l, { app(Samples.driving.copy(cameraOnly = true, gpsSpeed = 33f), Samples.settings.copy(view = ViewMode.CAMERA, cameraOnly = true, showDiagnostics = l == Device.Large)) }, driving = true))
            }
            for (l in listOf(Device.Pip, Device.Pip.copy(name = "pipday", qualifiers = "en-rGB-w240dp-h135dp-land-notnight-xhdpi"), Device.Pip.copy(name = "pip43", qualifiers = "de-rDE-w200dp-h150dp-land-night-xhdpi"))) {
                add(Shot("drive", l, { app(Samples.driving) }, pip = true))
                add(Shot("critical", l, { app(Samples.with(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, near)) }, pip = true, moment = if (l.name == "pip") "critical" else "drive"))
                add(Shot("caution", l, { app(Samples.with(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, Samples.following.copy(speed = 142 / 3.6f))) }, pip = true))
                add(Shot("learning", l, { app(Samples.driving.copy(reading = Samples.following.copy(calibration = 0.4f, calibrated = false, limit = Limit.Unknown))) }, pip = true))
                add(Shot("blind", l, { app(Samples.driving.copy(reading = Samples.following.copy(sight = Sight.BLIND, sightReason = SightReason.COVERED))) }, pip = true))
                add(Shot("waiting", l, { app(waits) }, pip = true))
            }
            for (l in listOf(Device.Tall, Device.Wide, Device.DayEnglish, Device.Large)) {
                add(Shot("headuphelp", l, { app(standing) }) { tap("Head-up") })
                if (l != Device.Large) add(Shot("destination", l, { app(standing) }) { tap(if (l == Device.DayEnglish) "Route" else "Ziel") })
            }
            for (l in listOf(Device.Tall, Device.Wide, Device.SmallWide)) add(Shot("headup", l, { app(standing, Samples.settings.copy(headUpFlipped = l == Device.Tall)) }) { tap("Head-up"); tap("Anzeigen"); app.drive.state.value = Samples.driving })
            add(Shot("headupfast", Device.Wide, { app(standing, Samples.settings.copy(headUpFlipped = false)) }) { tap("Head-up"); tap("Anzeigen"); app.drive.state.value = Samples.with(AlertKind.SPEEDING, AlertLevel.CAUTION, Samples.following.copy(speed = 142 / 3.6f)) })
            add(Shot("headupbrake", Device.Wide, { app(standing, Samples.settings.copy(headUpFlipped = false)) }) { tap("Head-up"); tap("Anzeigen"); app.drive.state.value = Samples.with(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, near) })
        }

        private val pages = listOf(Device.Tall, Device.Wide, Device.DayEnglish, Device.Large, Device.Small, Device.Tablet)
        private fun Device.t(de: String, en: String) = if (qualifiers.startsWith("de")) de else en

        private fun first() = buildList {
            for (l in pages) {
                add(Shot("first1", l, newcomer))
                add(Shot("first2", l, newcomer) { tap(l.t("Weiter", "Next")) })
                add(Shot("first4", l, newcomer) { repeat(3) { tap(l.t("Weiter", "Next")) }; tap(l.t("Ich habe das verstanden. Ich fahre und bin verantwortlich.", "I have understood this. I drive, and I am responsible.")) })
                val accepted: Steps.() -> Unit = { repeat(3) { tap(l.t("Weiter", "Next")) }; tap(l.t("Ich habe das verstanden. Ich fahre und bin verantwortlich.", "I have understood this. I drive, and I am responsible.")); tap(l.t("Zustimmen und weiter", "Accept and continue")) }
                val later = l.t("Jetzt nicht", "Not now")
                add(Shot("first5", l, newcomer) { accepted() })
                add(Shot("first8", l, newcomer) { accepted(); repeat(3) { tap(later) } })
                add(Shot("first9", l, newcomer) { accepted(); repeat(3) { tap(later) }; type("golf"); tap("VW Golf VII 1.4 TSI") })
                add(Shot("first10", l, newcomer) { accepted(); repeat(3) { tap(later) }; tap(l.t("Später", "Later")); })
            }
        }

        private fun rest() = buildList {
            for (l in pages) {
                val trips = l.t("Fahrten", "Trips")
                val car = l.t("Auto", "Car")
                val settings = l.t("Einstellungen", "Settings")
                add(Shot("home", l, { app() }))
                add(Shot("trips", l, { app() }) { tap(trips) })
                if (l != Device.Tablet) add(Shot("trip", l, { app(DriveState(finishedTrip = 12)) }))
                if (l != Device.Tablet) for (i in 1..3) add(Shot("trip-$i", l, { app(DriveState(finishedTrip = 12)) }) { down(i) })
                add(Shot("replay", l, { app(DriveState(finishedTrip = 12)) }) { tap(l.t("In 3D ansehen", "Watch in 3D")); slide(l.t("Stelle in der Fahrt", "Position in the trip"), 1149.5f / 2280) })
                add(Shot("logbook", l, { app() }) { tap(trips); tap(l.t("Fahrtenbuch", "Logbook")) })
                add(Shot("practice", l, { app() }) { tap(trips); tap(l.t("Übungsfahrten", "Practice drives")) })
                add(Shot("car", l, { app() }) { tap(car) })
                add(Shot("carcosts", l, { app() }) { tap(car); down(3) })
                add(Shot("caredit", l, { app() }) { tap(car); tap(l.t("Auto bearbeiten", "Edit car")) })
                add(Shot("fillup", l, { app() }) { tap(car); tap(l.t("Tankfüllung eintragen", "Add fill-up")) })
                add(Shot("settings", l, { app() }) { tap(settings) })
                add(Shot("settings-1", l, { app() }) { tap(settings); down() })
                add(Shot("warnings", l, { app() }) { tap(settings); tap(l.t("Warnungen", "Warnings")) })
                add(Shot("pro", l, { app(pro = free) }) { tap(settings); tap("Pro") })
                add(Shot("pro-1", l, { app(pro = free) }) { tap(settings); tap("Pro"); down(3) })
                add(Shot("privacy", l, { app() }) { tap(settings); tap(l.t("Datenschutz", "Privacy")) })
                add(Shot("chips", l, { app() }) { tap(settings); tap(l.t("Chips dieses Handys", "Chips of this phone")) })
                add(Shot("about", l, { app() }) { tap(settings); tap(l.t("Über die App", "About the app")) })
            }
            add(Shot("replay", Device.SmallWide, { app(DriveState(finishedTrip = 12)) }) { tap("In 3D ansehen"); slide("Stelle in der Fahrt", 1149.5f / 2280) })
            add(Shot("licences", Device.Tall, { app() }) { tap("Einstellungen"); tap("Über die App"); tap("Lizenzen") })
            add(Shot("homefree", Device.Tall, { app(pro = free) }))
            add(Shot("homenew", Device.Tall, { FakeApp(cars = emptyList(), trips = emptyList(), views = StillViews, state = DriveState(problems = setOf(Problem.NO_CAMERA_PERMISSION))) }))
            add(Shot("tripsnone", Device.Tall, { FakeApp(trips = emptyList(), views = StillViews) }) { tap("Fahrten") })
            add(Shot("tripfree", Device.Tall, { app(DriveState(finishedTrip = 12), pro = free) }))
            add(Shot("tripfree-1", Device.Tall, { app(DriveState(finishedTrip = 12), pro = free) }) { down() })
            for (l in listOf(Device.Tall, Device.DayEnglish, Device.Large, Device.Small)) {
                add(Shot("homehints", l, { app(DriveState(problems = setOf(Problem.STORAGE_FULL)), pro = ProStatus(ProKind.TRIAL, 1)) }))
                add(Shot("share", l, { app(DriveState(finishedTrip = 12)) }) { tap(l.t("Fahrt teilen", "Share trip")) })
                add(Shot("privacy-1", l, { app() }) { tap(l.t("Einstellungen", "Settings")); tap(l.t("Datenschutz", "Privacy")); down() })
                add(Shot("incidentsfailed", l, { FakeApp(views = StillViews, clips = listOf(IncidentClip(1, Samples.millis(2026, 12, 9, 17, 12), 24.0, false))).apply { incidents.room = false } }) { tap(l.t("Einstellungen", "Settings")); tap(l.t("Gesicherte Videos", "Saved videos")); tap(l.t("Teilen", "Share")) })
            }
            add(Shot("incidents", Device.Tall, { FakeApp(views = StillViews, clips = listOf(IncidentClip(1, Samples.millis(2026, 12, 9, 17, 12), 24.0, false), IncidentClip(2, Samples.millis(2026, 11, 20, 8, 3), 31.0, true))) }) { tap("Einstellungen"); tap("Gesicherte Videos") })
            for (l in pages + Device.SmallWide) {
                val open: Steps.() -> Unit = { tap(l.t("Einstellungen", "Settings")); tap(l.t("Zweites Handy", "Second phone")) }
                add(Shot("link", l, { twoPhones() }) { open() })
                add(Shot("link-1", l, { twoPhones() }) { open(); down() })
                add(Shot("linkoff", l, { FakeApp(views = StillViews, pro = free, grants = AppPermission.entries.associateWith { Grant.ASKABLE }) }) { open() })
                val show: Steps.() -> Unit = { open(); tap("Pixel 9") }
                fun shown(name: String, state: Receiving, flipped: Boolean = false) = add(Shot(name, l, { twoPhones(flipped) }) { show(); app.link.receiving.value = state; later(100) })
                shown("glass", Receiving.Connected(arrived), flipped = l == Device.Tall)
                shown("glassfast", Receiving.Connected(arrived.copy(speed = 142 / 3.6f, demo = true, alert = Alert(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 0), headway = 0.6f)))
                shown("glassblind", Receiving.Connected(arrived.copy(sight = Sight.BLIND, sightReason = SightReason.GLARE, headway = null, limit = Limit.Kmh(80, false))))
                shown("glasslearning", Receiving.Connected(arrived.copy(calibrated = false, headway = null, limit = Limit.Unknown)))
                shown("glassbrake", Receiving.Connected(arrived.copy(alert = Alert(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, 1, 0))))
                shown("glasswaiting", Receiving.Connected(arrived.copy(speed = 0f, sight = Sight.BLIND, headway = null, waiting = true)))
                shown("glasslost", Receiving.Lost, flipped = l == Device.Tall)
                shown("glasswait", Receiving.Connecting)
                shown("glassversion", Receiving.WrongVersion("ADAS Miles 1.2.10"))
                if (l == Device.Tall) shown("glassended", Receiving.Ended)
            }
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("linkdrive", l, { FakeApp(standing, Samples.settings.copy(secondPhone = true), views = StillViews) }) { tap("Head-up"); tap("Mit einem zweiten Handy"); app.link.sending.value = Sending.Connected("Galaxy S21"); later(100) })
            for (l in listOf(Device.Arabic, Device.TabletTall)) { add(Shot("home", l, { app() })); add(Shot("trips", l, { app() }) { tap("Trips") }); add(Shot("trip", l, { app(DriveState(finishedTrip = 12)) })) }
        }

        /** The whole way after an accident, first with nothing noted, then with everything. */
        private fun accidents() = buildList {
            for (l in pages + Device.SmallWide) {
                val help = l.t("Unfallhilfe", "Accident help")
                val none = { FakeApp(views = StillViews) }
                val some = { FakeApp(views = StillViews, accidents = Samples.accidents) }
                val all = { FakeApp(views = StillViews, accidents = listOf(Samples.accident)) }
                val next = l.t("Weiter", "Next")
                val skip = l.t("Überspringen", "Skip")
                val way: Steps.(Int) -> Unit = { n -> tap(help); tap(l.t("Unfallhilfe starten", "Start accident help")); listOf(skip, next, next, skip, skip, skip, skip).take(n).forEach { tap(it) } }
                add(Shot("accidents", l, some) { tap(help) })
                for (n in 0..7) add(Shot("accident${n + 1}", l, none) { way(n) })
                for (n in listOf(0, 1, 2, 4, 7)) add(Shot("accident${n + 1}-1", l, none) { way(n); down() })
                val report: Steps.() -> Unit = { tap(help); tap("Deutzer Freiheit 14, 50679 Köln") }
                add(Shot("report", l, some) { report() })
                add(Shot("report-1", l, some) { report(); down() })
                add(Shot("report-photos", l, all) { report(); tap(l.t("Fotos machen", "Take photos")) })
                add(Shot("report-others", l, all) { report(); tap(l.t("Wer war beteiligt?", "Who was involved?")) })
                add(Shot("report-story", l, all) { report(); tap(l.t("Was ist passiert?", "What happened?")) })
            }
            add(Shot("accidentsnone", Device.Tall, { FakeApp(views = StillViews) }) { tap("Unfallhilfe") })
            add(Shot("accidentphoto", Device.Tall, { FakeApp(views = StillViews, accidents = listOf(Samples.accident)) }) { tap("Unfallhilfe"); tap("Deutzer Freiheit 14, 50679 Köln"); tap("Fotos machen"); tap("Foto 2") })
            add(Shot("accidenttime", Device.Tall, { FakeApp(views = StillViews, accidents = listOf(Samples.accident)) }) { tap("Unfallhilfe"); tap("Deutzer Freiheit 14, 50679 Köln"); tap("Zeitpunkt"); tap("Weiter") })
            add(Shot("accidenttrouble", Device.Tall, { FakeApp(views = StillViews, grants = AppPermission.entries.associateWith { Grant.ASKABLE }).apply { system.phone = false; accidents.here = null; accidents.unsaved.value = true } }) { tap("Unfallhilfe"); tap("Unfallhilfe starten"); tap("Überspringen"); tap("112 anrufen") })
        }

        /** The display for rough ground in every state it knows. */
        private fun offRoad() = buildList {
            val all = listOf(Device.Tall, Device.Wide, Device.DayEnglish, Device.DayWide, Device.Small, Device.SmallWide, Device.Tablet, Device.TabletTall, Device.Arabic)
            val few = listOf(Device.Tall, Device.Wide, Device.DayEnglish, Device.DayWide)
            val narrow = few + Device.SmallWide + Device.Small
            val out = OffRoadSamples.forward
            val back = OffRoadSamples.back
            fun shot(name: String, l: Device, o: OffRoad?, left: Float? = o?.way?.left, aside: Float = 0f, standing: Boolean = false, ground: Boolean = false, pip: Boolean = false, page: Boolean = false, fake: FakeOffRoad = FakeOffRoad(way = OffRoadSamples.way(left, aside), ground = OffRoadSamples.ground), settings: Settings = OffRoadSamples.settings, reading: (Reading) -> Reading = { it }, steps: Steps.() -> Unit = {}) =
                add(Shot("off-$name", l, { FakeApp(OffRoadSamples.drive(if (ground) o?.copy(sees = true) else o, standing).let { it.copy(reading = reading(it.reading!!)) }, settings, views = StillViews, offRoad = fake) }, driving = !pip && !page, pip = pip, steps = steps))
            for (l in all) {
                shot("out", l, out)
                shot("back", l, back)
                shot("unknown", l, OffRoad(), fake = FakeOffRoad(way = null), reading = { it.copy(speed = null) })
                shot("background", l, back, ground = true)
            }
            for (l in listOf(Device.Tall, Device.Wide, Device.Tablet, Device.TabletTall, Device.DayEnglish, Device.DayWide, Device.Small, Device.SmallWide)) {
                shot("outground", l, out, ground = true)
                shot("limit", l, back.copy(side = -26.4f, nose = -33.1f))
                shot("standing", l, out.copy(zeroed = false), standing = true)
            }
            for (l in narrow) {
                shot("limitside", l, out.copy(side = 26.4f))
                shot("notzero", l, out.copy(zeroed = false))
                shot("unsure", l, back.copy(way = back.way.copy(state = WayBackState.UNSURE, arrow = null, bend = null, bendIn = null, sigma = 41f), placeSigma = 41f))
                shot("starting", l, out.copy(place = PlaceSource.STARTING, placeSigma = null, heading = null, altitude = null, climbed = null, way = WayBack()), fake = FakeOffRoad(way = null))
                shot("lost", l, back.copy(place = PlaceSource.LOST, placeSigma = null, way = back.way.copy(state = WayBackState.UNSURE, arrow = null, bend = null, bendIn = null)))
                shot("beside", l, back.copy(way = back.way.copy(state = WayBackState.BESIDE, aside = 34f, arrow = 71f, bend = null, bendIn = null)), aside = -34f)
                shot("arrived", l, back.copy(side = 1.2f, nose = -2.4f, way = back.way.copy(state = WayBackState.ARRIVED, arrow = null, left = 4f, bend = null, bendIn = null)), standing = true)
                shot("critical", l, back.copy(side = -26f), reading = { it.copy(alert = Alert(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, 1, 1)) })
                shot("caution", l, back, reading = { it.copy(alert = Alert(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 1)) })
                shot("high", l, out.copy(altitude = 1874f, climbed = -612f))
                shot("record", l, back.copy(recorder = RecorderState(RecorderMode.RUNNING, 1523, 1_690_000_000)))
                shot("hidden", l, back.copy(recorder = RecorderState(RecorderMode.RUNNING, 4523, 1_690_000_000))) { later(9000) }
            }
            for (l in narrow) {
                shot("silent", l, back.copy(place = PlaceSource.LOST, placeSigma = null, zeroed = false, way = back.way.copy(state = WayBackState.UNSURE, arrow = null, bend = null, bendIn = null)), reading = { it.copy(sight = Sight.BLIND, sightReason = SightReason.COVERED) })
                shot("rough", l, back.copy(place = PlaceSource.ROUGH, placeSigma = 40f))
                shot("zeroold", l, out.copy(zeroOld = true), standing = true)
                shot("unsurestanding", l, back.copy(way = back.way.copy(state = WayBackState.UNSURE, arrow = null, bend = null, bendIn = null, sigma = 41f), placeSigma = 41f), standing = true)
                shot("nodirection", l, out.copy(place = PlaceSource.ROUGH, heading = null), fake = FakeOffRoad(way = OffRoadSamples.withoutDirection()))
            }
            for (l in few) {
                shot("zerooldask", l, out.copy(zeroOld = true), standing = true, page = true) { tap(l.t("Auf null", "Set zero")) }
                shot("detour", l, back, fake = FakeOffRoad(way = OffRoadSamples.detour()))
                shot("coasting", l, back.copy(place = PlaceSource.COASTING))
                shot("pale", l, back.copy(place = PlaceSource.COASTING)) { app.now += 3000; app.drive.state.value = OffRoadSamples.drive(back.copy(place = PlaceSource.COASTING, side = -7.2f)) }
                shot("hot", l, out.copy(recorder = RecorderState(RecorderMode.PAUSED_HOT, 1523)))
                shot("full", l, out.copy(recorder = RecorderState(RecorderMode.FULL, 1523)))
                shot("failed", l, out.copy(recorder = RecorderState(RecorderMode.FAILED, 2)))
                shot("learning", l, out, reading = { it.copy(calibration = 0.4f, calibrated = false) })
                shot("blind", l, out, reading = { it.copy(sight = Sight.BLIND, sightReason = SightReason.COVERED) })
                shot("fast", l, out.copy(speed = 117 / 3.6f, side = 0f, nose = -0.3f, altitude = 1874f, climbed = -612f, way = out.way.copy(recorded = 23_400f)), settings = OffRoadSamples.settings.copy(miles = l.qualifiers.startsWith("en")))
                shot("far", l, back.copy(way = back.way.copy(left = 23_400f, bendIn = 1_240f), placeSigma = 90f))
                shot("zero", l, out.copy(zeroed = false), standing = true, page = true) { tap(l.t("Auf null", "Set zero")) }
                shot("new", l, out, standing = true, page = true) { tap(l.t("Neuer Weg", "New way")) }
            }
            for (l in listOf(Device.Pip, Device.Pip.copy(name = "pipday", qualifiers = "en-rGB-w240dp-h135dp-land-notnight-xhdpi"), Device.Pip.copy(name = "pip43", qualifiers = "de-rDE-w200dp-h150dp-land-night-xhdpi"))) {
                shot("out", l, out, pip = true)
                shot("limit", l, out.copy(side = 27f), pip = true)
                shot("record", l, out.copy(recorder = RecorderState(RecorderMode.RUNNING, 4523)), pip = true)
                shot("recordcaution", l, out.copy(recorder = RecorderState(RecorderMode.RUNNING, 1523)), pip = true, reading = { it.copy(alert = Alert(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, 1, 1)) })
                shot("recordhot", l, out.copy(recorder = RecorderState(RecorderMode.PAUSED_HOT, 1523)), pip = true)
                shot("unknown", l, null, pip = true, reading = { it.copy(speed = null) })
                shot("critical", l, out, pip = true, reading = { it.copy(alert = Alert(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, 1, 1)) })
            }
            for (l in pages + Device.SmallWide) {
                val settings = l.t("Einstellungen", "Settings")
                val off = { FakeApp(views = StillViews, offRoad = FakeOffRoad(OffRoadSamples.recordings)) }
                val recordings = l.t("Aufnahmen", "Recordings")
                add(Shot("off-notice", l, off) { tap(settings); tap(l.t("Gelände-Modus", "Off-road mode")) })
                add(Shot("off-notice-1", l, off) { tap(settings); tap(l.t("Gelände-Modus", "Off-road mode")); down() })
                shot("recordnotice", l, out, standing = true, page = true) { tap(l.t("Aufnahme", "Record")) }
                add(Shot("off-settings", l, { FakeApp(settings = OffRoadSamples.settings, views = StillViews) }) { tap(settings); show(recordings) })
                add(Shot("off-recordings", l, off) { tap(settings); tap(recordings) })
                add(Shot("off-packing", l, { off().apply { this.offRoad!!.packed = { awaitCancellation() } } }) { tap(settings); tap(recordings); tap(l.t("Teilen", "Share")) })
                add(Shot("off-privacy", l, off) { tap(settings); tap(l.t("Datenschutz", "Privacy")); down(); show(l.t("Alle Fahrten löschen", "Delete all trips")) })
            }
            add(Shot("off-recordingsnone", Device.Tall, { FakeApp(views = StillViews) }) { tap("Einstellungen"); tap("Aufnahmen") })
            add(Shot("off-recordingsall", Device.Tall, { FakeApp(views = StillViews, offRoad = FakeOffRoad(OffRoadSamples.recordings)) }) { tap("Einstellungen"); tap("Aufnahmen"); tap("Alle Aufnahmen löschen") })
            for (l in listOf(Device.Tall, Device.Wide, Device.DayEnglish, Device.SmallWide)) add(Shot("off-entry", l, { app(standing) }, driving = true))
        }

        @JvmStatic @ParameterizedRobolectricTestRunner.Parameters(name = "{0}")
        fun shots(): List<Shot> = (drives() + offRoad() + first() + rest() + accidents()).let { all -> System.getProperty("miles.only")?.let { o -> all.filter { Regex(o).containsMatchIn(it.toString()) } } ?: all }
    }
}
