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
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.RoadUser
import com.adasmiles.contracts.SeenRoadUser
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.contracts.ViewMode
import com.adasmiles.ui.sample.FakeApp
import com.adasmiles.ui.sample.Samples
import com.github.takahirom.roborazzi.ExperimentalRoborazziApi
import com.github.takahirom.roborazzi.RoborazziOptions
import com.github.takahirom.roborazzi.RoborazziTaskType
import com.github.takahirom.roborazzi.captureScreenRoboImage
import java.io.File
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
    fun down(times: Int = 1) { repeat(times) { rule.onAllNodes(hasScrollAction()).onLast().performTouchInput { swipeUp(startY = height * 0.9f, endY = height * 0.12f, durationMillis = 900) } }; rule.waitForIdle() }
    fun type(text: String) { rule.onAllNodes(hasSetTextAction()).onFirst().performTextInput(text); rule.waitForIdle() }
    fun slide(what: String, share: Float) { rule.onNodeWithContentDescription(what).performSemanticsAction(SemanticsActions.SetProgress) { it(share) }; rule.waitForIdle() }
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
        private val near = Samples.following.copy(leadDistance = 15f, leadRelativeSpeed = -9f, headway = 0.5f)
        private val seen = listOf(
            SeenRoadUser(1, RoadUser.CAR, 41f, -0.4f, -1f, reliable = true, inPath = true, left = 0.354f, top = 0.45f, rightEdge = 0.442f, bottom = 0.535f),
            SeenRoadUser(2, RoadUser.CAR, 68f, 3.2f, 2f, reliable = true, inPath = false, left = 0.513f, top = 0.462f, rightEdge = 0.56f, bottom = 0.51f),
            SeenRoadUser(3, RoadUser.CAR, 11f, -5.8f, 3f, reliable = false, inPath = false, left = 0f, top = 0.455f, rightEdge = 0.137f, bottom = 0.6f),
        )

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
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("hidden", l, { app(Samples.driving, Samples.settings.copy(incidentVideo = true)) }, driving = true) { later(9000) })
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("incident", l, { app(standing, Samples.settings.copy(incidentVideo = true)) }, driving = true))
            add(Shot("free", Device.Tall, { app(Samples.driving, pro = free) }, driving = true))
            add(Shot("free", Device.Wide, { app(Samples.driving, pro = free) }, driving = true))
            add(Shot("demo", Device.Tall, { app(Samples.driving.copy(phase = DrivePhase.DEMO, reading = Samples.following.copy(demo = true))) }, driving = true))
            add(Shot("top", Device.Tall, { app(Samples.driving, Samples.settings.copy(view = ViewMode.TOP)) }, driving = true))
            for (l in listOf(Device.Tall, Device.Wide)) add(Shot("camera", l, { app(Samples.driving.copy(reading = Samples.following.copy(roadUsers = seen)), Samples.settings.copy(view = ViewMode.CAMERA, showDiagnostics = l == Device.Tall)) }, driving = true))
            for (l in listOf(Device.Pip, Device.Pip.copy(name = "pipday", qualifiers = "en-rGB-w240dp-h135dp-land-notnight-xhdpi"), Device.Pip.copy(name = "pip43", qualifiers = "de-rDE-w200dp-h150dp-land-night-xhdpi"))) {
                add(Shot("drive", l, { app(Samples.driving) }, pip = true))
                add(Shot("critical", l, { app(Samples.with(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, near)) }, pip = true, moment = if (l.name == "pip") "critical" else "drive"))
                add(Shot("caution", l, { app(Samples.with(AlertKind.TOO_CLOSE, AlertLevel.CAUTION, Samples.following.copy(speed = 142 / 3.6f))) }, pip = true))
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
                add(Shot("about", l, { app() }) { tap(settings); tap(l.t("Über die App", "About the app")) })
            }
            add(Shot("replay", Device.SmallWide, { app(DriveState(finishedTrip = 12)) }) { tap("In 3D ansehen"); slide("Stelle in der Fahrt", 1149.5f / 2280) })
            add(Shot("licences", Device.Tall, { app() }) { tap("Einstellungen"); tap("Über die App"); tap("Lizenzen") })
            add(Shot("homefree", Device.Tall, { app(pro = free) }))
            add(Shot("homenew", Device.Tall, { FakeApp(cars = emptyList(), trips = emptyList(), views = StillViews, state = DriveState(problems = setOf(Problem.NO_CAMERA_PERMISSION))) }))
            add(Shot("tripsnone", Device.Tall, { FakeApp(trips = emptyList(), views = StillViews) }) { tap("Fahrten") })
            add(Shot("tripfree", Device.Tall, { app(DriveState(finishedTrip = 12), pro = free) }))
            add(Shot("tripfree-1", Device.Tall, { app(DriveState(finishedTrip = 12), pro = free) }) { down() })
            add(Shot("share", Device.Tall, { app(DriveState(finishedTrip = 12)) }) { tap("Fahrt teilen") })
            add(Shot("incidents", Device.Tall, { FakeApp(views = StillViews, clips = listOf(IncidentClip(1, Samples.millis(2026, 12, 9, 17, 12), 24.0, false), IncidentClip(2, Samples.millis(2026, 11, 20, 8, 3), 31.0, true))) }) { tap("Einstellungen"); tap("Gesicherte Videos") })
            for (l in listOf(Device.Arabic, Device.TabletTall)) { add(Shot("home", l, { app() })); add(Shot("trips", l, { app() }) { tap("Trips") }); add(Shot("trip", l, { app(DriveState(finishedTrip = 12)) })) }
        }

        @JvmStatic @ParameterizedRobolectricTestRunner.Parameters(name = "{0}")
        fun shots(): List<Shot> = (drives() + first() + rest()).let { all -> System.getProperty("miles.only")?.let { o -> all.filter { Regex(o).containsMatchIn(it.toString()) } } ?: all }
    }
}
