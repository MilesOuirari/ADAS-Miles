package com.adasmiles.ui

import android.app.Activity
import android.content.Intent
import android.graphics.Bitmap
import android.net.Uri
import android.provider.MediaStore
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isRoot
import androidx.compose.ui.test.junit4.v2.createEmptyComposeRule
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.performTouchInput
import androidx.core.content.IntentCompat
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.RecorderState
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.ui.accident.TakePhoto
import com.adasmiles.ui.sample.FakeApp
import com.adasmiles.ui.sample.FakeOffRoad
import com.adasmiles.ui.sample.OffRoadSamples
import com.adasmiles.ui.sample.Samples
import com.adasmiles.ui.welcome.TERMS_VERSION
import kotlin.math.abs
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Uses the app as a driver would: what a touch leads to, and what must not happen. */
@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [37])
class AppTest {
    @get:Rule val rule = createEmptyComposeRule()

    private inner class Use(val stage: TestStage, val app: FakeApp, val act: Steps = Steps(rule, app)) {
        private fun nodes(text: String, part: Boolean) = rule.onAllNodes(hasText(text, substring = part) or hasContentDescription(text, substring = part))
        fun count(text: String, part: Boolean = false) = nodes(text, part).fetchSemanticsNodes().size
        fun shows(text: String, part: Boolean = false) = assertTrue("\"$text\" is not shown", count(text, part) > 0)
        fun hides(text: String, part: Boolean = false) = assertEquals("\"$text\" is shown", 0, count(text, part))
        fun button(text: String) = rule.onNode((hasText(text) or hasContentDescription(text)) and hasClickAction())
        fun set(state: DriveState) { app.drive.state.value = state; rule.waitForIdle() }
        fun back() { stage.back(); rule.waitForIdle() }
    }

    private fun use(app: FakeApp, device: Device = Device.Tall, pip: Boolean = false, test: Use.() -> Unit) =
        TestStage(app, device, pip).use { rule.waitForIdle(); Use(it, app).test() }

    private val free = ProStatus(ProKind.FREE)
    private val crash = Samples.with(AlertKind.CLOSING_IN, AlertLevel.CRITICAL)
    private val standing = Samples.driving.copy(reading = Samples.following.copy(speed = 0f))
    private fun newcomer(settings: Settings = Settings()) = FakeApp(settings = settings, cars = emptyList(), trips = emptyList(), grants = AppPermission.entries.associateWith { Grant.ASKABLE })
    private val accept = "Ich habe das verstanden. Ich fahre und bin verantwortlich."

    // First start

    @Test fun theSafetyNoticeCannotBeSkipped() = use(newcomer()) {
        repeat(3) { act.tap("Weiter") }
        button("Zustimmen und weiter").assertIsNotEnabled()
        act.tap("Zustimmen und weiter")
        shows("Bevor du fährst")
        assertEquals(0, app.settings.settings.value.acceptedTermsVersion)
        act.tap(accept)
        act.tap("Zustimmen und weiter")
        assertEquals(TERMS_VERSION, app.settings.settings.value.acceptedTermsVersion)
        assertFalse(app.settings.settings.value.onboardingDone)
    }

    @Test fun theFirstStartLeadsToTheDemoAndHome() = use(newcomer()) {
        repeat(3) { act.tap("Weiter") }
        act.tap(accept)
        act.tap("Zustimmen und weiter")
        shows("Ohne diese Erlaubnis")
        act.tap("Erlauben")
        assertEquals(listOf("request CAMERA"), app.system.calls)
        repeat(3) { act.tap("Jetzt nicht") }
        act.type("golf")
        act.tap("VW Golf VII 1.4 TSI")
        shows("Drei Maße")
        act.tap("Weiter")
        assertEquals("the car is saved and in use", app.cars.cars.value.single(), app.cars.active.value)
        act.tap("Demofahrt")
        assertEquals(listOf("demo"), app.drive.calls)
        assertTrue(app.settings.settings.value.onboardingDone)
        set(DriveState())
        shows("Fahrt starten")
    }

    @Test fun aChangedNoticeIsShownOnceMore() = use(newcomer(Samples.settings.copy(acceptedTermsVersion = 0))) {
        hides("Fahrt starten")
        act.tap(accept)
        act.tap("Zustimmen und weiter")
        shows("Fahrt starten")
    }

    @Test fun theFirstStartSurvivesTheEndOfTheProcess() = use(newcomer()) {
        repeat(3) { act.tap("Weiter") }
        act.tap(accept)
        stage.endProcess()
        rule.waitForIdle()
        shows("Bevor du fährst")
        act.tap("Zustimmen und weiter")
        shows("Ohne diese Erlaubnis")
        back()
        shows("Bevor du fährst")
    }

    @Test fun theWayBackLeadsPastWhatIsAllowedAlready() = use(newcomer()) {
        repeat(3) { act.tap("Weiter") }
        act.tap(accept)
        act.tap("Zustimmen und weiter")
        for (p in listOf(AppPermission.CAMERA, AppPermission.LOCATION)) { app.system.grants.value += p to Grant.GRANTED; rule.waitForIdle() }
        act.tap("Jetzt nicht")
        shows("Welches Auto fährst du?")
        back()
        shows("Jetzt nicht")
        back()
        shows("Bevor du fährst")
    }

    // Pages

    @Test fun everyTabOpensItsPageAndBackLeadsHome() = use(FakeApp()) {
        for ((tab, mark) in listOf("Fahrten" to "Dezember 2026", "Auto" to "Tankfüllungen", "Einstellungen" to "Anzeige")) {
            act.tap(tab)
            shows(mark)
            back()
            shows("Fahrt starten")
        }
        back()
        assertTrue(stage.closed)
    }

    @Test fun onAWidePhoneTheTabLeadsBackToItsList() = use(FakeApp(), Device.Wide) {
        act.tap("Fahrten")
        act.tap("Privat")
        act.tap("Bonn – Königswinter")
        shows("So bist du gefahren")
        act.tap("Fahrten")
        shows("Dezember 2026")
        hides("So bist du gefahren")
        act.tap("Bonn – Königswinter")
        act.tap("In 3D ansehen")
        hides("Einstellungen")
    }

    @Test fun whatWasChosenSurvivesTurningThePhoneAndTheEndOfTheProcess() = use(FakeApp()) {
        act.tap("Fahrten")
        act.tap("Dienstlich")
        fun filtered() { shows("Köln, Deutz – Düsseldorf"); hides("Bonn – Königswinter") }
        filtered()
        stage.turn("de-rDE-w852dp-h393dp-land-night-xhdpi")
        rule.waitForIdle()
        filtered()
        stage.endProcess()
        rule.waitForIdle()
        filtered()
    }

    /** The pages are built beside the tabs instead of above them: for them nothing may change. */
    @Test fun anOpenQuestionStaysWhenThePhoneIsTurned() = use(FakeApp(DriveState(finishedTrip = 12))) {
        act.tap("Fahrt löschen")
        for (way in listOf(Device.Wide, Device.Tall)) {
            stage.turn(way.qualifiers)
            rule.waitForIdle()
            shows("Diese Fahrt löschen?")
        }
    }

    @Test fun theTripBesideTheListIsStillThereAfterItsReplay() = use(FakeApp(), Device.Tablet) {
        act.tap("Fahrten")
        act.tap("Bonn – Königswinter")
        fun beside() = assertEquals("in the list and as a title", 2, count("Bonn – Königswinter"))
        beside()
        act.tap("In 3D ansehen")
        hides("Bonn – Königswinter")
        back()
        beside()
    }

    @Test fun whatWasEnteredAboutATripIsSavedOnTheWayBack() = use(FakeApp(DriveState(finishedTrip = 10))) {
        act.tap("Dienstlich")
        act.type("Messe Köln")
        back()
        shows("Fahrt starten")
        fun saved() = app.trips.trips.value.first { it.id == 10L }
        assertEquals(TripPurpose.BUSINESS, saved().purpose)
        assertEquals("Messe Köln", saved().business.destination)
        assertEquals(listOf("edit"), app.trips.calls)
        // Only looking changes nothing.
        act.tap("Fahrten")
        act.tap("Bonn – Königswinter")
        back()
        assertEquals(listOf("edit"), app.trips.calls)
    }

    @Test fun whatWasTypedAboutACarIsNotThrownAwayUnasked() = use(FakeApp()) {
        val ask = "Änderungen verwerfen?"
        act.tap("Auto")
        act.tap("Auto bearbeiten")
        back()
        hides(ask)
        act.tap("Auto bearbeiten")
        rule.onNode(hasText(Samples.golf.name) and hasSetTextAction()).performTextReplacement("Der Rote")
        back()
        shows(ask)
        act.tap("Abbrechen")
        shows("Der Rote")
        // The tab leads back like the arrow does.
        act.tap("Zurück")
        shows(ask)
        act.tap("Verwerfen")
        shows(Samples.golf.name)

        act.tap("Tankfüllung eintragen")
        act.type("41,3")
        back()
        shows(ask)
        act.tap("Abbrechen")
        shows("41,3")
        act.tap("Speichern")
        hides(ask)
        assertEquals(41.3, app.cars.fills.value.maxBy { it.id }.amount, 1e-9)
    }

    @Test fun fromTheProPageTheTabLeadsBackToTheCar() = use(FakeApp(pro = free), Device.Wide) {
        act.tap("Auto")
        act.tap("Kostenlos und Pro vergleichen")
        hides("Tankfüllungen")
        act.tap("Auto")
        shows("Tankfüllungen")

        act.tap("Auto bearbeiten")
        rule.onNode(hasText(Samples.golf.name) and hasSetTextAction()).performTextReplacement("Der Rote")
        act.tap("Kostenlos und Pro vergleichen")
        act.tap("Einstellungen")
        shows("Anzeige")
        act.tap("Auto")
        shows("Der Rote")
    }

    @Test fun onAWidePhoneTheTabAsksToo() = use(FakeApp(), Device.Wide) {
        act.tap("Auto")
        act.tap("Tankfüllung eintragen")
        act.type("41,3")
        act.tap("Auto")
        shows("Änderungen verwerfen?")
        act.tap("Abbrechen")
        // Another tab keeps the page for later.
        act.tap("Fahren")
        act.tap("Auto")
        shows("41,3")
    }

    /** Before the first car is set up, a drive makes one by itself. Nothing is known about it. */
    @Test fun theOwnCarIsAskedForUntilSomethingIsKnownAboutIt() = use(FakeApp(cars = listOf(CarProfile(id = 1, name = "Mein Auto")))) {
        shows("Ohne dein Auto sind Verbrauch und Abstände nur grob.")
        act.tap("Auto einrichten")
        act.tap("Aus der Liste wählen")
        act.type("golf")
        act.tap("VW Golf VII 1.4 TSI")
        act.tap("Speichern")
        assertEquals("the trips stay with it", 1L, app.cars.cars.value.single().id)
        hides("Ohne dein Auto", part = true)
    }

    @Test fun theLastDayOfTheTrialIsTheSameOnBothPages() = use(FakeApp(pro = ProStatus(ProKind.TRIAL, 1))) {
        hides("morgen", part = true)
        shows("Letzter Tag deines Tests", part = true)
        act.tap("Kostenlos und Pro vergleichen")
        shows("Test, letzter Tag")
    }

    @Test fun aVideoThatCannotBeSharedSaysSo() = use(FakeApp(clips = listOf(IncidentClip(1, Samples.NOW, 24.0, false)))) {
        act.tap("Einstellungen")
        act.tap("Gesicherte Videos")
        app.incidents.room = false
        act.tap("Teilen")
        shows("Das hat nicht geklappt")
        assertEquals(emptyList<String>(), app.system.calls)
        act.tap("OK")
        hides("Das hat nicht geklappt")
        app.incidents.room = true
        act.tap("Teilen")
        assertEquals(listOf("share content://incident/1 video/mp4"), app.system.calls)
    }

    // A full phone: nothing may end the app, and what was typed stays

    private val noRoom = "Auf dem Handy ist kein Platz mehr."
    private fun Use.refused(what: String) { shows(noRoom); act.tap("OK"); hides(noRoom); shows(what) }

    @Test fun withoutRoomACarStaysAsTyped() = use(FakeApp()) {
        app.disk.full = true
        act.tap("Auto")
        act.tap("Auto bearbeiten")
        rule.onNode(hasText(Samples.golf.name) and hasSetTextAction()).performTextReplacement("Der Rote")
        act.tap("Speichern")
        refused("Der Rote")
        app.disk.full = false
        act.tap("Speichern")
        hides(noRoom)
        assertEquals("Der Rote", app.cars.cars.value.single().name)
        shows("Tankfüllungen")
    }

    @Test fun withoutRoomANewCarIsNotStoredTwice() = use(FakeApp()) {
        act.tap("Auto")
        act.tap("Auto hinzufügen")
        act.type("golf")
        act.tap("VW Golf VII 1.4 TSI")
        app.cars.fullAfterSaving = true
        act.tap("Speichern")
        refused("Speichern")
        app.disk.full = false
        act.tap("Speichern")
        assertEquals(2, app.cars.cars.value.size)
        assertEquals("in use", app.cars.cars.value.last(), app.cars.active.value)
    }

    @Test fun withoutRoomAFillUpStaysAsTyped() = use(FakeApp()) {
        app.disk.full = true
        act.tap("Auto")
        act.tap("Tankfüllung eintragen")
        act.type("41,3")
        act.tap("Speichern")
        refused("41,3")
        app.disk.full = false
        act.tap("Speichern")
        assertEquals(41.3, app.cars.fills.value.maxBy { it.id }.amount, 1e-9)
    }

    @Test fun withoutRoomThePurposeOfATripStaysAsTyped() = use(FakeApp(DriveState(finishedTrip = 9))) {
        app.disk.full = true
        act.tap("Dienstlich")
        act.type("Messe Köln")
        act.tap("Speichern")
        refused("Messe Köln")
        // Also for whoever leaves the page and comes back when there is room again.
        back()
        refused("Fahrt starten")
        app.disk.full = false
        act.tap("Fahrten")
        act.tap("Bonn – Königswinter")
        shows("Messe Köln")
        back()
        assertEquals("Messe Köln", app.trips.trips.value.first { it.id == 9L }.business.destination)
        assertEquals("stored once", listOf("edit"), app.trips.calls)
    }

    @Test fun withoutRoomNothingIsDeleted() = use(FakeApp(DriveState(finishedTrip = 12), clips = listOf(IncidentClip(1, Samples.NOW, 24.0, false)))) {
        app.disk.full = true
        act.tap("Fahrt löschen")
        act.tap("Löschen")
        refused("Fahrt löschen")
        back()
        act.tap("Einstellungen")
        act.tap("Gesicherte Videos")
        act.tap("Behalten")
        refused("Gesicherte Videos")
        act.tap("Löschen")
        act.tap("Löschen", last = true)
        refused("Gesicherte Videos")
        assertEquals(listOf(false), app.incidents.clips.value.map { it.kept })
        assertTrue(app.trips.trips.value.any { it.id == 12L })
    }

    @Test fun withoutRoomTheFirstStartGoesOn() = use(newcomer()) {
        repeat(3) { act.tap("Weiter") }
        act.tap(accept)
        act.tap("Zustimmen und weiter")
        repeat(3) { act.tap("Jetzt nicht") }
        act.type("golf")
        act.tap("VW Golf VII 1.4 TSI")
        app.disk.full = true
        act.tap("Weiter")
        refused("Demofahrt")
        act.tap("Demofahrt")
        assertEquals(listOf("demo"), app.drive.calls)
    }

    /** During a drive nothing covers the warnings. The driver reads it afterwards. */
    @Test fun aFullPhoneSaysNothingDuringADrive() = use(FakeApp()) {
        app.disk.full = true
        act.tap("Auto")
        act.tap("Tankfüllung eintragen")
        act.type("41,3")
        act.tap("Speichern")
        shows(noRoom)
        set(Samples.driving)
        hides(noRoom)
        set(DriveState())
        shows(noRoom)
    }

    // More than one car

    @Test fun litresAndKilowattHoursAreNotAdded() {
        val electric = Samples.commute.copy(id = 13, carId = 2)
        val two = listOf(Samples.golf, Samples.zoe)
        use(FakeApp(cars = two)) {
            shows("l/100\u00A0km", part = true)
            // The unit is that of the trips, not that of the car in use.
            runBlocking { app.cars.choose(2) }
            rule.waitForIdle()
            shows("l/100\u00A0km", part = true)
            hides("kWh/100\u00A0km", part = true)
        }
        val november = Samples.trips.first { it.id == 3L }
        use(FakeApp(cars = two, trips = listOf(Samples.commute, electric, november))) {
            hides("/100\u00A0km", part = true)
            act.tap("Fahrten")
            assertEquals("only November", 1, count("/100\u00A0km", part = true))
            runBlocking { app.cars.delete(2) }
            rule.waitForIdle()
            assertEquals("also when one of them was deleted", 1, count("/100\u00A0km", part = true))
        }
    }

    @Test fun aDeletedCarStaysWithItsTripsAndInTheLogbook() = use(FakeApp(cars = listOf(Samples.golf, Samples.zoe))) {
        runBlocking { app.cars.delete(1) }
        rule.waitForIdle()
        act.tap("Fahrten")
        act.tap("Bonn – Königswinter")
        shows("l/100\u00A0km", part = true)
        hides("kWh/100\u00A0km", part = true)
        back()
        act.tap("Fahrtenbuch")
        act.tap("${Samples.golf.name} (gelöscht)")
        shows("6")
        act.tap("Erstellen und teilen")
        assertEquals(listOf("export PDF of 1"), app.trips.calls)
    }

    @Test fun aDeletedTripStaysInTheLogbookUntilAllAreDeleted() = use(FakeApp(DriveState(finishedTrip = 12))) {
        act.tap("Fahrt löschen")
        shows("Der Eintrag im Fahrtenbuch bleibt", part = true)
        act.tap("Löschen")
        act.tap("Fahrten")
        act.tap("Fahrtenbuch")
        shows("6")
        runBlocking { app.trips.deleteAll() }
        rule.waitForIdle()
        shows("In diesem Zeitraum gibt es keine Fahrten.")
    }

    @Test fun anUnsavedPurposeIsNotLost() = use(FakeApp(DriveState(finishedTrip = 10))) {
        act.tap("Dienstlich")
        act.type("Messe Köln")
        stage.endProcess()
        rule.waitForIdle()
        shows("Messe Köln")
        assertEquals(emptyList<String>(), app.trips.calls)
        act.tap("Speichern")
        val saved = app.trips.trips.value.first { it.id == 10L }
        assertEquals(TripPurpose.BUSINESS, saved.purpose)
        assertEquals("Messe Köln", saved.business.destination)
    }

    // Drive

    @Test fun oneTouchDoesNotEndTheDrive() = use(FakeApp(Samples.driving)) {
        act.tap("Ende. Halten oder zweimal tippen, um die Fahrt zu beenden")
        act.later(4500)
        act.tap("Ende. Halten oder zweimal tippen, um die Fahrt zu beenden")
        assertEquals("the first touch is forgotten", emptyList<String>(), app.drive.calls)
        act.tap("Nochmal. Halten oder zweimal tippen, um die Fahrt zu beenden")
        assertEquals(listOf("stop"), app.drive.calls.take(1))
    }

    @Test fun holdingEndsTheDriveAndItsSummaryOpensOnce() = use(FakeApp(Samples.driving)) {
        val end = rule.onNode(hasContentDescription("Ende.", substring = true))
        rule.mainClock.autoAdvance = false
        end.performTouchInput { down(center) }
        rule.mainClock.advanceTimeBy(600)
        assertEquals(emptyList<String>(), app.drive.calls)
        rule.mainClock.advanceTimeBy(600)
        rule.mainClock.autoAdvance = true
        rule.waitForIdle()
        assertEquals(listOf("stop", "seen"), app.drive.calls)
        shows("Bonn – Köln, Deutz")
        shows("Auf der Strecke")
        back()
        shows("Fahrt starten")
        stage.endProcess()
        rule.waitForIdle()
        shows("Fahrt starten")
    }

    @Test fun backDoesNotEndTheDrive() = use(FakeApp(Samples.driving)) {
        back()
        assertFalse(stage.closed)
        assertEquals(emptyList<String>(), app.drive.calls)
        assertTrue(app.system.screenOn)
        set(DriveState())
        assertFalse(app.system.screenOn)
    }

    /** The display needs more than everything else that stays on meanwhile. */
    @Test fun aWaitingDriveDimsTheDisplayUntilItIsTouched() = use(FakeApp(standing)) {
        set(standing.copy(waiting = true))
        shows("Fahrt wartet")
        shows("Geht von selbst weiter, wenn du fährst")
        assertNull("first there is time to read it", app.system.light)
        act.later(31_000)
        assertTrue("${app.system.light}", app.system.light!! < 0.2f)
        act.tap("Ziel")
        assertNull(app.system.light)
        act.later(31_000)
        assertTrue("${app.system.light}", app.system.light!! < 0.2f)
        set(Samples.driving)
        assertNull(app.system.light)
        hides("Fahrt wartet")
    }

    @Test fun aCriticalWarningCoversEveryPanel() = use(FakeApp(standing)) {
        act.tap("Ziel")
        shows("Wohin?")
        set(crash)
        shows("BREMSEN!")
        set(standing)
        hides("BREMSEN!")
        back()
        act.tap("Head-up")
        set(crash)
        shows("BREMSEN!")
        set(standing)
        act.tap("Anzeigen")
        set(crash)
        shows("BREMSEN!")
    }

    @Test fun duringACriticalWarningNothingElseIsSaid() = use(FakeApp(Samples.driving)) {
        shows("Kosten")
        set(crash.copy(problems = setOf(Problem.LOCATION_OFF)))
        shows("BREMSEN!")
        hides("Kein Standort")
        shows("118 km/h")
    }

    @Test fun nobodyTypesAtSpeed() = use(FakeApp(Samples.driving)) {
        act.tap("Ziel")
        rule.onAllNodes(hasSetTextAction()).assertCountEquals(0)
        shows("Tippen geht nur im Stand. Deine Orte gehen mit einem Tipp.")
        act.tap("Köln, Deutz")
        assertEquals(listOf("Köln, Deutz"), app.navigation.asked)
        assertEquals(listOf("pip"), app.system.calls)
        hides("Wohin?")
    }

    @Test fun aDestinationFromHomeStartsTheDriveFirst() = use(FakeApp()) {
        act.tap("Mit Ziel")
        act.type("Flughafen Köln")
        act.tap("Route starten")
        assertEquals(listOf("start"), app.drive.calls)
        assertEquals(listOf("Flughafen Köln"), app.navigation.asked)
        assertEquals(listOf("pip"), app.system.calls)
    }

    @Test fun withoutAMapAppTheDriveGoesOn() = use(FakeApp().apply { navigation.installed = false }) {
        act.tap("Mit Ziel")
        act.type("Flughafen Köln")
        act.tap("Route starten")
        shows("Auf diesem Handy ist keine Karten-App.")
        assertEquals(emptyList<String>(), app.system.calls)
        assertEquals(DrivePhase.DRIVING, app.drive.state.value.phase)
    }

    @Test fun withoutAnyPermissionTheDriveAsksFirst() = use(FakeApp(grants = AppPermission.entries.associateWith { Grant.BLOCKED })) {
        act.tap("Fahrt starten")
        assertEquals(emptyList<String>(), app.drive.calls)
        assertEquals("the system does not ask any more", listOf("open APP"), app.system.calls)
    }

    // Head-up display

    @Test fun theHeadUpDisplayWaitsUntilTheCarStands() = use(FakeApp(Samples.driving)) {
        act.tap("Head-up")
        shows("Nur im Stand")
        hides("Anzeigen")
        set(standing)
        act.tap("Head-up")
        shows("Keine Kollisionswarnung")
        assertNull(app.system.light)
        act.tap("Anzeigen")
        assertEquals(app.settings.settings.value.headUpBrightness, app.system.light)
        // Whoever has put it down drives off.
        set(Samples.with(AlertKind.TOO_CLOSE, AlertLevel.CAUTION))
        val texts = rule.onAllNodes(hasText("", substring = true), useUnmergedTree = true).fetchSemanticsNodes().size
        assertTrue("$texts elements", texts in 3..4)
        rule.onAllNodes(isRoot())[0].performTouchInput { down(center); up() }
        rule.waitForIdle()
        shows("Ansicht")
        assertNull(app.system.light)
    }

    /** Lying flat, the camera sees the ceiling. Whatever else is said: a limit from before is an old one. */
    @Test fun whileTheCameraIsBlindTheWindscreenShowsNoLimit() = use(FakeApp(standing)) {
        act.tap("Head-up")
        act.tap("Anzeigen")
        set(Samples.driving)
        shows("Tempolimit 120")
        val blind = Samples.driving.copy(reading = Samples.following.copy(sight = Sight.BLIND, sightReason = SightReason.COVERED))
        for (state in Problem.entries.map { blind.copy(problems = setOf(it)) } + blind + blind.copy(restAfterS = 7200.0)) {
            set(state)
            assertEquals("${state.problems} ${state.restAfterS}", 0, count("Tempolimit 120"))
        }
    }

    @Test fun theNextDriveDoesNotBeginAsHeadUpDisplay() = use(FakeApp(standing)) {
        fun open() { act.tap("Head-up"); act.tap("Anzeigen"); hides("Ansicht") }
        open()
        // It ended by itself.
        set(DriveState())
        shows("Fahrt starten")
        set(standing)
        shows("Ansicht")
        open()
        app.drive.state.value = DriveState()
        stage.endProcess()
        set(Samples.driving)
        shows("Ansicht")
    }

    /** What the windscreen turns round again. */
    @Test fun theHeadUpDisplayIsMirroredUpsideDown() {
        fun picture(flipped: Boolean): Bitmap {
            var b: Bitmap? = null
            use(FakeApp(standing, Samples.settings.copy(headUpFlipped = flipped))) {
                act.tap("Head-up")
                act.tap("Anzeigen")
                b = rule.onRoot().captureToImage().asAndroidBitmap()
            }
            return b!!
        }
        val plain = picture(false)
        val mirrored = picture(true)
        fun light(b: Bitmap, x: Int, y: Int) = (b.getPixel(x, y) shr 8) and 255
        var turned = 0L
        var same = 0L
        for (y in 0 until plain.height step 3) for (x in 0 until plain.width step 3) {
            turned += abs(light(plain, x, y) - light(mirrored, x, plain.height - 1 - y))
            same += abs(light(plain, x, y) - light(mirrored, x, y))
        }
        assertTrue("$turned $same", turned * 10 < same)
    }

    // Small window

    @Test fun theSmallWindowShowsOnlyWhatMatters() = use(FakeApp(Samples.driving), Device.Pip, pip = true) {
        shows("118 km/h")
        shows("Tempolimit 120")
        rule.onAllNodes(hasClickAction()).assertCountEquals(0)
        hides("Kosten")
        set(crash)
        shows("BREMSEN!")
    }

    @Test fun theSmallWindowSaysWhyNoWarningsCome() = use(FakeApp(Samples.driving), Device.Pip, pip = true) {
        val r = Samples.following
        for ((why, reading) in listOf(
            "Kamera sieht nichts" to r.copy(sight = Sight.BLIND, sightReason = SightReason.COVERED),
            "Schlechte Sicht" to r.copy(sight = Sight.REDUCED, sightReason = SightReason.DARK),
            "Kamera lernt noch" to r.copy(calibrated = false, calibration = 0.4f),
        )) {
            set(Samples.driving.copy(reading = reading))
            shows(why)
            set(Samples.driving)
            hides(why)
        }
    }

    // Pro

    @Test fun theFreeDriveHasNoOffers() = use(FakeApp(Samples.driving, pro = free)) {
        shows("118 km/h")
        for (x in listOf("Tempolimit 120", "Kosten", "Head-up")) hides(x)
        fun quiet() = hides("Pro", part = true)
        quiet()
        set(Samples.driving.copy(phase = DrivePhase.DEMO))
        quiet()
        set(crash)
        shows("BREMSEN!")
        quiet()
    }

    @Test fun lockedPartsAreExplainedOnce() = use(FakeApp(DriveState(finishedTrip = 12), pro = free)) {
        hides("In 3D ansehen")
        hides("So bist du gefahren")
        act.down(4)
        assertEquals(1, count("Kostenlos und Pro vergleichen"))
        for (x in listOf("3D-Wiederholung", "Kosten und Verbrauch", "Wertung und Tipps")) shows(x)
        act.tap("Kostenlos und Pro vergleichen")
        shows("Was du bekommst")
    }

    @Test fun pricesComeFromTheStoreAlone() = use(FakeApp(pro = free)) {
        act.tap("Einstellungen")
        act.tap("Pro")
        shows("11,11 €")
        act.tap("Jahresabo für 11,11 € kaufen")
        assertEquals(listOf(ProOffer.YEARLY), app.pro.bought)
        shows("Abo verwalten oder kündigen")
        hides("kaufen", part = true)
        act.tap("Abo verwalten oder kündigen")
        assertEquals(listOf("open SUBSCRIPTIONS"), app.system.calls)
    }

    @Test fun withoutTheStoreThereIsNothingToBuy() = use(FakeApp(pro = free).apply { pro.prices.value = emptyList() }) {
        act.tap("Einstellungen")
        act.tap("Pro")
        shows("Der Store ist nicht erreichbar. Die Preise erscheinen hier, sobald er antwortet.")
        hides("€", part = true)
        act.tap("Käufe wiederherstellen")
        shows("Der Store kennt keinen Kauf für dieses Konto.")
    }

    @Test fun theExportNeedsPro() {
        use(FakeApp(pro = free)) {
            act.tap("Fahrten")
            act.tap("Fahrtenbuch")
            shows("Fahrtenbuch als Datei")
            hides("Erstellen und teilen")
        }
        use(FakeApp()) {
            act.tap("Fahrten")
            act.tap("Fahrtenbuch")
            act.tap("Erstellen und teilen")
            assertEquals(listOf("export PDF of 1"), app.trips.calls)
            assertEquals(listOf("share content://logbook application/pdf"), app.system.calls)
        }
    }

    // Privacy

    @Test fun aTripIsSharedWithoutPlacesUnlessAsked() {
        use(FakeApp(DriveState(finishedTrip = 12))) {
            act.tap("Fahrt teilen")
            act.tap("Teilen", last = true)
            assertEquals(listOf("share places=false"), app.trips.calls)
        }
        use(FakeApp(DriveState(finishedTrip = 12))) {
            act.tap("Fahrt teilen")
            act.tap("Orte mitschicken")
            act.tap("Teilen", last = true)
            assertEquals(listOf("share places=true"), app.trips.calls)
        }
    }

    @Test fun deletingAsksFirst() = use(FakeApp(DriveState(finishedTrip = 12))) {
        act.tap("Fahrt löschen")
        act.tap("Abbrechen")
        assertEquals(emptyList<String>(), app.trips.calls)
        act.tap("Fahrt löschen")
        act.tap("Löschen")
        assertEquals(listOf("delete"), app.trips.calls)
        shows("Fahrt starten")
        assertNull(app.trips.trips.value.find { it.id == 12L })
    }

    // Settings

    @Test fun settingsAreKept() = use(FakeApp()) {
        fun now() = app.settings.settings.value
        act.tap("Einstellungen")
        act.tap("Tag")
        act.tap("Meilen")
        act.tap("Orte speichern")
        assertEquals(listOf(Look.DAY, true, false), listOf(now().look, now().miles, now().savePlaces))
        act.tap("Warnungen")
        act.tap("Spur")
        act.slide("Lautstärke", 0.4f)
        assertTrue(now().warnLaneDrift)
        assertEquals(0.4f, now().volume, 0.001f)
        back()
        act.tap("Auto")
        shows("mi", part = true)
    }

    /** A screen reader hears the state, not only the words. */
    @Test fun theComparisonCanBeHeard() = use(FakeApp(pro = free)) {
        act.tap("Einstellungen")
        act.tap("Pro")
        fun state(title: String) = rule.onNode(hasText(title)).fetchSemanticsNode().config.getOrNull(SemanticsProperties.StateDescription)
        assertEquals("Kostenlos und in Pro", state("Warnungen"))
        assertEquals("Nur in Pro", state("Tempolimits"))
    }

    // After an accident

    private val here = "Deutzer Freiheit 14, 50679 Köln"
    private fun Use.report() = app.accidents.list.value.single()
    private fun Use.begin() { act.tap("Unfallhilfe"); act.tap("Unfallhilfe starten") }
    /** Opens [step] from the finished report. */
    private fun Use.openStep(step: String) { act.tap("Unfallhilfe"); act.tap(here); act.tap(step) }
    private fun reported(vararg reports: AccidentReport = arrayOf(Samples.accident)) = FakeApp(accidents = reports.toList())

    @Test fun theStepsLeadToTheReport() = use(FakeApp()) {
        begin()
        act.tap("Alle sind in Sicherheit")
        shows(here)
        act.tap("Nein")
        act.tap("Weiter")
        shows("Alkohol oder Drogen könnten im Spiel sein.")
        act.tap("Weiter")
        act.tap("Überspringen")
        hides("Weiter")
        act.type("BN-XY 123")
        act.tap("Weiter")
        act.tap("Überspringen")
        shows("Gib keine Schuld zu")
        act.tap("Überspringen")
        shows("Dein Bericht")
        shows("Fehlt: Name, Versicherung")
        assertEquals("the photos were skipped", setOf(AccidentStep.SAFE, AccidentStep.INJURED, AccidentStep.POLICE, AccidentStep.OTHERS), report().done)
        assertEquals(listOf(false, "BN-XY 123", "K-AM 1420"), listOf(report().injured, report().other.single().plate, report().ownPlate))
        back()
        shows("Weiter mit dem Bericht von 17:05")
        act.tap("Weiter mit dem Bericht von 17:05")
        act.tap("PDF erstellen und teilen")
        assertEquals(listOf("share content://report application/pdf"), app.system.calls)
        back()
        shows("Unfallhilfe starten")
        assertEquals("one report", 1, app.accidents.calls.count { it == "begin" })
    }

    @Test fun backGoesStepByStepAndTheReportLeadsToEveryStep() = use(FakeApp()) {
        begin()
        repeat(3) { act.tap(if (it == 0) "Überspringen" else "Weiter") }
        shows("Fotos machen")
        back()
        shows("Brauchst du die Polizei?")
        assertTrue("skipped is not done", AccidentStep.SAFE !in report().done)
        act.tap("Zum Bericht")
        act.tap("Was ist passiert?")
        back()
        shows("Dein Bericht")
        act.tap("Sind alle in Sicherheit?")
        act.tap("Alle sind in Sicherheit")
        shows("Dein Bericht")
        back()
        shows("Deine Berichte")
        back()
        shows("Fahrt starten")
    }

    @Test fun anAccidentReportSurvivesEverything() = use(reported()) {
        openStep("Wer war beteiligt?")
        rule.onNode(hasText("BN-XY 123")).performTextReplacement("SU-AB 9")
        assertEquals("there without a button", "SU-AB 9", report().other.single().plate)
        assertEquals("the rest stays", Samples.accident.other.single().copy(plate = "SU-AB 9"), report().other.single())
        stage.turn("de-rDE-w852dp-h393dp-land-night-xhdpi")
        rule.waitForIdle()
        shows("SU-AB 9")
        stage.endProcess()
        rule.waitForIdle()
        shows("SU-AB 9")
        back()
        shows("Dein Bericht")
    }

    @Test fun theAppNeverCallsByItself() = use(FakeApp()) {
        act.tap("Unfallhilfe")
        shows("Auf Anrufen tippst du selbst.", part = true)
        act.tap("112 anrufen")
        assertEquals(listOf("dial 112"), app.system.calls)
        act.tap("Unfallhilfe starten")
        repeat(2) { act.tap(if (it == 0) "Überspringen" else "Weiter") }
        act.tap("110 anrufen")
        app.system.phone = false
        act.tap("110 anrufen")
        shows("Dieses Gerät kann nicht telefonieren. Ruf mit einem anderen Handy die 110 an.")
        act.tap("Weiter")
        act.tap("Überspringen")
        hides("Dieses Gerät", part = true)
        act.tap("0800 250 260 0 anrufen")
        assertEquals("dial 0800 250 260 0", app.system.calls.last())
        shows("Dieses Gerät", part = true)
        act.type("BN-XY 123")
        rule.onAllNodes(hasSetTextAction() and hasText("Versicherung")).onFirst().performTextInput("Muster")
        rule.waitForIdle()
        hides("0800 250 260 0 anrufen")
    }

    private fun Use.askCamera() = act.tap("Foto aufnehmen").let { shadowOf(stage.screen).nextStartedActivityForResult }
    private fun Use.answer(requestCode: Int, result: Int) { stage.screen.activityResultRegistry.dispatchResult(requestCode, result, null); rule.waitForIdle() }

    /** The camera is large: while it is open, the phone may stop the app behind it. */
    @Test fun aPhotoArrivesAlsoAfterTheEndOfTheProcess() = use(reported(Samples.accident.copy(photos = emptyList()))) {
        openStep("Fotos machen")
        val asked = askCamera()
        assertEquals(MediaStore.ACTION_IMAGE_CAPTURE, asked.intent.action)
        val address = Uri.parse("content://photo/1")
        assertEquals(address, IntentCompat.getParcelableExtra(asked.intent, MediaStore.EXTRA_OUTPUT, Uri::class.java))
        // Asked directly: this version of Android would still add it by itself when the camera app starts.
        val own = TakePhoto.createIntent(stage.screen, address)
        assertEquals("the camera app may write there", address, own.clipData?.getItemAt(0)?.uri)
        assertTrue(own.flags and Intent.FLAG_GRANT_WRITE_URI_PERMISSION != 0)
        stage.endProcess()
        answer(asked.requestCode, Activity.RESULT_OK)
        assertEquals(listOf("photo true"), app.accidents.calls)
        shows("Foto 1")
    }

    @Test fun aPhotoArrivesAlsoWhenThePhoneWasTurnedForIt() = use(reported(Samples.accident.copy(photos = emptyList()))) {
        openStep("Fotos machen")
        val asked = askCamera()
        stage.turn("de-rDE-w852dp-h393dp-land-night-xhdpi")
        answer(asked.requestCode, Activity.RESULT_OK)
        assertEquals(listOf("photo true"), app.accidents.calls)
        val second = askCamera()
        stage.turn("de-rDE-w393dp-h852dp-night-xhdpi")
        answer(second.requestCode, Activity.RESULT_OK)
        assertEquals(listOf("1.jpg", "2.jpg"), report().photos)
    }

    @Test fun aPhotoCanFailAndBeDeleted() = use(reported(Samples.accident.copy(photos = listOf("1.jpg")))) {
        openStep("Fotos machen")
        answer(askCamera().requestCode, Activity.RESULT_CANCELED)
        assertEquals("the address is cleaned up", listOf("photo false"), app.accidents.calls)
        hides("Das Foto ist nicht angekommen", part = true)
        app.accidents.photo = false
        answer(askCamera().requestCode, Activity.RESULT_OK)
        shows("Das Foto ist nicht angekommen", part = true)
        act.tap("Foto 1")
        act.tap("Foto löschen")
        act.tap("Abbrechen")
        assertEquals(1, report().photos.size)
        act.tap("Foto löschen")
        act.tap("Löschen")
        assertEquals(emptyList<String>(), report().photos)
    }

    @Test fun withoutTheCameraTheDriverIsToldWhatToDo() {
        for ((grant, call) in listOf(Grant.ASKABLE to "request CAMERA", Grant.BLOCKED to "open APP")) use(reported().apply { system.grants.value += AppPermission.CAMERA to grant }) {
            openStep("Fotos machen")
            shows("Android öffnet die Kamera erst", part = true)
            act.tap("Foto aufnehmen")
            assertNull(shadowOf(stage.screen).nextStartedActivityForResult)
            assertEquals(listOf(call), app.system.calls)
        }
        use(reported()) {
            openStep("Fotos machen")
            shadowOf(stage.screen.application).checkActivities(true)
            act.tap("Foto aufnehmen")
            shows("Die Kamera lässt sich von hier nicht öffnen", part = true)
        }
    }

    @Test fun thePlaceIsLookedForAsSoonAsItIsAllowed() = use(FakeApp(grants = AppPermission.entries.associateWith { Grant.ASKABLE }).apply { accidents.here = null }) {
        begin()
        act.tap("Überspringen")
        act.tap("Position suchen")
        assertEquals(listOf("request LOCATION"), app.system.calls)
        app.accidents.here = 50.93841 to 6.98217
        app.system.grants.value += AppPermission.LOCATION to Grant.GRANTED
        rule.waitForIdle()
        shows("N 50.93841°, E 6.98217°")
        shows(here)
        act.tap("Position entfernen")
        assertNull(report().lat)
        assertEquals("the address may be right all the same", here, report().place)
        app.accidents.locating.value = setOf(report().id)
        rule.waitForIdle()
        shows("Die Position wird gesucht")
        hides("Position suchen")
    }

    @Test fun severalPeopleAreKeptApart() = use(reported()) {
        openStep("Wer war beteiligt?")
        hides("Person 1")
        act.tap("Weitere Person")
        shows("Person 2")
        act.tap("Person 2 entfernen")
        assertEquals("nothing was in it", 1, report().other.size)
        act.tap("Weitere Person")
        act.tap("Person 1 entfernen")
        act.tap("Abbrechen")
        assertEquals(2, report().other.size)
        act.tap("Person 1 entfernen")
        act.tap("Löschen")
        assertEquals(listOf(OtherParty()), report().other)
    }

    @Test fun theHelpIsThereAfterTheDriveAndNotDuringIt() {
        val now = Samples.commute.copy(endMillis = Samples.NOW - 5 * 60_000)
        use(FakeApp(Samples.driving, trips = listOf(now))) {
            hides("Unfallhilfe")
            set(DriveState(finishedTrip = now.id))
            shows("Bonn – Köln, Deutz")
            act.tap("Unfallhilfe")
            shows("Unfallhilfe starten")
        }
        for (quiet in listOf(Samples.commute, now.copy(demo = true))) use(FakeApp(DriveState(finishedTrip = now.id), trips = listOf(quiet))) {
            shows("Fahrt löschen")
            hides("Unfallhilfe")
            back()
            shows("Unfallhilfe")
        }
    }

    @Test fun aReportIsDeletedOnlyAfterAQuestion() = use(reported()) {
        act.tap("Unfallhilfe")
        act.tap("Bericht löschen")
        shows("Kopien, die du geteilt hast, bleiben beim Empfänger.", part = true)
        act.tap("Abbrechen")
        assertEquals(1, app.accidents.list.value.size)
        act.tap("Bericht löschen")
        act.tap("Löschen")
        assertEquals(listOf("delete"), app.accidents.calls)
        hides("Deine Berichte")
        shows("Unfallhilfe starten")
    }

    /** The report says how long the trip is kept, but the video goes much earlier. */
    @Test fun theVideoOfTheAccidentCanBeKept() {
        val then = Samples.accident.timeMillis
        val day = 86_400_000L
        val clips = listOf(IncidentClip(1, then - 3 * day, 20.0, kept = false), IncidentClip(2, then - 60_000, 20.0, kept = false))
        use(FakeApp(accidents = listOf(Samples.accident), clips = clips)) {
            act.tap("Unfallhilfe")
            act.tap(here)
            shows("nach 14 Tagen gelöscht", part = true)
            act.tap("Behalten")
            assertEquals(listOf(false, true), app.incidents.clips.value.map { it.kept })
            hides("nach 14 Tagen gelöscht", part = true)
            shows("Es wird behalten", part = true)
        }
        use(FakeApp(accidents = listOf(Samples.accident), clips = clips.take(1))) {
            act.tap("Unfallhilfe")
            act.tap(here)
            hides("Behalten")
        }
    }

    @Test fun aReportThatIsGoneClosesItsPage() = use(reported()) {
        openStep("Was ist passiert?")
        app.accidents.list.value = emptyList()
        rule.waitForIdle()
        shows("Unfallhilfe starten")
    }

    @Test fun twoTouchesMakeOneReport() = use(FakeApp()) {
        app.accidents.ready.value = false
        act.tap("Unfallhilfe")
        repeat(2) { act.tap("Unfallhilfe starten") }
        app.accidents.ready.value = true
        rule.waitForIdle()
        shows("Sind alle in Sicherheit?")
        assertEquals(listOf("begin", "locate"), app.accidents.calls)
    }

    @Test fun troubleWithTheReportIsSaid() = use(reported().apply { accidents.document = null }) {
        act.tap("Unfallhilfe")
        act.tap(here)
        act.tap("PDF erstellen und teilen")
        shows("Das hat nicht geklappt")
        assertEquals(emptyList<String>(), app.system.calls)
        assertFalse("not shared, so not finished", AccidentStep.SUMMARY in report().done)
        app.accidents.unsaved.value = true
        rule.waitForIdle()
        shows("Der Bericht lässt sich gerade nicht speichern", part = true)
    }

    /** The clocks at the place of the accident count, not those of the phone. */
    @Test fun theTimeCanBeCorrected() = use(reported(Samples.accident.copy(zoneId = "America/New_York"))) {
        act.tap("Unfallhilfe")
        act.tap(here)
        shows("Do., 10. Dez. 2026, 10:25")
        act.tap("Zeitpunkt")
        act.tap("Weiter")
        rule.onNode(hasSetTextAction() and hasText("10")).performTextReplacement("09")
        act.tap("OK")
        assertEquals(Samples.accident.timeMillis - 3_600_000, report().timeMillis)
        act.tap("Zeitpunkt")
        act.tap("Weiter")
        rule.onNode(hasSetTextAction() and hasText("09")).performTextReplacement("23")
        act.tap("OK")
        assertEquals("not in the future", Samples.NOW, report().timeMillis)
    }

    // Off-road

    private val limitWords = "Die App weiß nicht, wann dein Auto kippt"
    private fun rough(fake: FakeOffRoad = FakeOffRoad(), still: Boolean = false, offRoad: OffRoad = OffRoadSamples.forward) = FakeApp(OffRoadSamples.drive(offRoad, still), OffRoadSamples.settings, offRoad = fake)

    @Test fun offRoadIsSwitchedOnOnlyAfterItsLimitsWereSaid() = use(FakeApp(settings = Samples.settings.copy(cameraOnly = true))) {
        act.tap("Einstellungen")
        act.tap("Gelände-Modus")
        shows(limitWords, part = true)
        back()
        assertFalse("turning back changes nothing", app.settings.settings.value.offRoad)
        act.tap("Gelände-Modus")
        act.tap("Einschalten")
        assertEquals("the other one goes off with it", true to false, app.settings.settings.value.run { offRoad to cameraOnly })
        shows("Deine eigene Grenze. Die App weiß nicht, wann dein Auto kippt.")
        act.tap("20°")
        act.tap("35°", last = true)
        assertEquals(20 to 35, app.settings.settings.value.run { tiltSideLimit to tiltNoseLimit })
        act.tap("Nur Kamera")
        assertEquals(false to true, app.settings.settings.value.run { offRoad to cameraOnly })
        hides("20°")
        act.tap("Gelände-Modus")
        hides("Einschalten")
        assertEquals("said once is enough", true to false, app.settings.settings.value.run { offRoad to cameraOnly })
    }

    @Test fun aPhoneThatCannotDoItDoesNotOfferIt() = use(FakeApp(standing, OffRoadSamples.settings, offRoad = null)) {
        hides("Gelände")
        hides("Seitlich")
        set(DriveState())
        act.tap("Einstellungen")
        hides("Gelände-Modus")
        hides("Aufnahmen")
    }

    @Test fun whereTheRoadEndsOneTouchLeadsOffIt() = use(FakeApp(Samples.driving)) {
        hides("Gelände")
        set(standing)
        act.tap("Gelände")
        shows(limitWords, part = true)
        set(crash)
        shows("BREMSEN!")
        hides(limitWords, part = true)
        set(OffRoadSamples.drive(OffRoadSamples.forward, standing = true))
        act.tap("Gelände")
        act.tap("Einschalten")
        assertTrue(app.settings.settings.value.offRoad)
        shows("11 Grad nach rechts geneigt")
        shows("Nase 6 Grad nach oben")
        act.tap("Straße")
        assertFalse(app.settings.settings.value.offRoad)
        hides("11 Grad nach rechts geneigt")
        act.tap("Gelände")
        assertTrue("without the notice the second time", app.settings.settings.value.offRoad)
        shows("11 Grad nach rechts geneigt")
    }

    @Test fun warningsOfPeopleLieAboveTheTilt() = use(rough()) {
        for (kind in listOf(AlertKind.LANE_DRIFT, AlertKind.SPEEDING)) {
            set(OffRoadSamples.drive(OffRoadSamples.forward).run { copy(reading = reading!!.copy(alert = Alert(kind, AlertLevel.CAUTION, 1, 1))) })
            hides("Spur", part = true)
            hides("Zu schnell", part = true)
        }
        set(OffRoadSamples.drive(OffRoadSamples.forward).run { copy(reading = reading!!.copy(alert = Alert(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, 2, 1))) })
        shows("PERSON!")
        shows("11 Grad nach rechts geneigt")
    }

    @Test fun theOwnLimitIsSaidAloud() = use(rough(offRoad = OffRoadSamples.forward.copy(side = -25.2f))) {
        shows("25 Grad nach links geneigt. Deine Grenze")
        shows("Seitlich. Deine Grenze")
        set(OffRoadSamples.drive(OffRoadSamples.forward.copy(side = null)))
        shows("Seitliche Neigung unbekannt")
    }

    @Test fun theDemoShowsItsRoad() = use(rough()) {
        set(Samples.driving.copy(phase = DrivePhase.DEMO, reading = Samples.following.copy(demo = true)))
        hides("Rückweg")
        shows("118 km/h")
    }

    @Test fun theWayBackGoesOnAndOff() = use(rough()) {
        act.tap("Rückweg")
        set(OffRoadSamples.drive(OffRoadSamples.back))
        shows("410\u00A0m Start, geschätzt. 24 Grad nach rechts")
        act.tap("Rückweg")
        assertEquals(listOf("back true", "back false"), app.offRoad!!.calls)
    }

    /** Zero on a slope would make every number wrong, and a new way forgets the old one: both are asked, and only while standing. */
    @Test fun zeroAndANewWayAreAskedWhileStanding() = use(rough()) {
        hides("Auf null")
        hides("Neuer Weg")
        set(OffRoadSamples.drive(OffRoadSamples.forward, standing = true))
        act.tap("Auf null")
        act.tap("Abbrechen")
        assertEquals(emptyList<String>(), app.offRoad!!.calls)
        act.tap("Auf null")
        act.tap("Auf null setzen")
        act.tap("Neuer Weg")
        shows("Der aufgezeichnete Weg wird gelöscht", part = true)
        act.tap("Neuer Weg", last = true)
        assertEquals(listOf("zero", "new way"), app.offRoad!!.calls)
        act.tap("Auf null")
        set(OffRoadSamples.drive(OffRoadSamples.forward))
        hides("Ist der Boden hier eben?")
        set(OffRoadSamples.drive(OffRoadSamples.forward, standing = true))
        hides("Ist der Boden hier eben?")
        app.offRoad.level = false
        act.tap("Auf null")
        act.tap("Auf null setzen")
        shows("Nur im Stand", part = true)
    }

    @Test fun aRecordingStartsOnlyAfterTheNotice() = use(rough()) {
        act.tap("Aufnahme")
        shows("Nur im Stand", part = true)
        assertEquals(emptyList<String>(), app.offRoad!!.calls)
        set(OffRoadSamples.drive(OffRoadSamples.forward, standing = true))
        act.tap("Aufnahme")
        shows("Gesichter, Kennzeichen", part = true)
        act.tap("Zurück")
        assertEquals(emptyList<String>(), app.offRoad.calls)
        act.tap("Aufnahme")
        act.tap("Aufnahme starten")
        val running = OffRoadSamples.forward.copy(recorder = RecorderState(RecorderMode.RUNNING, 75))
        set(OffRoadSamples.drive(running))
        shows("Aufnahme: 1:15")
        act.tap("Aufnahme")
        set(OffRoadSamples.drive(OffRoadSamples.forward))
        act.tap("Aufnahme")
        assertEquals("once per drive is enough", listOf("record true", "record false", "record true"), app.offRoad.calls)
        set(OffRoadSamples.drive(running))
        act.tap("Straße")
        assertEquals("no recording goes on without its red dot", "record false", app.offRoad.calls.last())
    }

    /** The app stays open between two drives, and the next one may lead over somebody else's ground. */
    @Test fun theNoticeComesWithEveryDrive() = use(rough(still = true)) {
        act.tap("Aufnahme")
        act.tap("Aufnahme starten")
        set(DriveState())
        set(OffRoadSamples.drive(OffRoadSamples.forward, standing = true))
        act.tap("Aufnahme")
        shows("Gesichter, Kennzeichen", part = true)
        assertEquals(listOf("record true"), app.offRoad!!.calls)
    }

    @Test fun aZeroOfAnEarlierDriveIsAskedFor() = use(rough(still = true, offRoad = OffRoadSamples.forward.copy(zeroOld = true))) {
        shows("Nullpunkt prüfen")
        act.tap("Auf null")
        shows("Passt der Nullpunkt noch?")
        act.tap("Passt noch")
        act.tap("Auf null")
        act.tap("Auf null setzen")
        assertEquals(listOf("zero fits", "zero"), app.offRoad!!.calls)
        set(OffRoadSamples.drive(OffRoadSamples.forward, standing = true))
        hides("Nullpunkt prüfen")
        act.tap("Auf null")
        shows("Ist der Boden hier eben?")
    }

    @Test fun whoDrivesBackIsToldThatNobodyWarnsHim() = use(rough(offRoad = OffRoadSamples.back.copy(place = PlaceSource.LOST))) {
        hides("Warnt nicht")
        set(OffRoadSamples.drive(OffRoadSamples.back.copy(place = PlaceSource.LOST)).copy(problems = setOf(Problem.CAMERA_FAILED)))
        shows("Weg kurz verloren")
        shows("Warnt nicht")
    }

    @Test fun theGroundIsShownOnlyWhenTheCameraKnowsIt() = use(rough(FakeOffRoad(ground = OffRoadSamples.ground))) {
        hides("Boden voraus", part = true)
        set(OffRoadSamples.drive(OffRoadSamples.forward.copy(sees = true)))
        act.later(300)
        shows("Boden voraus, Hindernis, Weich, Steil, Verdeckt", part = true)
        app.offRoad!!.ground = null
        act.later(300)
        shows("Boden voraus")
    }

    @Test fun theSmallWindowShowsTheTilt() = use(rough(), Device.Pip, pip = true) {
        shows("11 Grad nach rechts geneigt")
        hides("Rückweg")
        hides("Aufnahme", part = true)
        for (m in listOf(RecorderMode.RUNNING to "1:15", RecorderMode.PAUSED_HOT to "Zu heiß")) {
            set(OffRoadSamples.drive(OffRoadSamples.forward.copy(recorder = RecorderState(m.first, 75))))
            shows("Aufnahme: " + m.second)
        }
    }

    @Test fun recordingsAreSharedAndDeleted() = use(FakeApp(offRoad = FakeOffRoad(OffRoadSamples.recordings))) {
        val off = app.offRoad!!
        val packed = CompletableDeferred<Unit>()
        off.packed = { packed.await() }
        act.tap("Einstellungen")
        act.tap("Aufnahmen")
        shows("2 Aufnahmen, 2,7", part = true)
        act.tap("Teilen")
        shows("Aufnahme wird gepackt")
        button("Alle Aufnahmen löschen").assertIsNotEnabled()
        stage.turn(Device.Wide.qualifiers)
        packed.complete(Unit)
        rule.waitForIdle()
        assertEquals(listOf("share content://offroad/b application/zip"), app.system.calls)
        off.room = false
        act.tap("Teilen", last = true)
        shows("Das hat nicht geklappt")
        act.tap("OK")
        act.tap("Löschen")
        act.tap("Löschen", last = true)
        assertEquals(listOf("a"), off.recordings.value.map { it.id })
        act.tap("Löschen")
        act.tap("Löschen", last = true)
        shows("Keine Aufnahmen")
    }

    @Test fun deletingEverythingTakesTheRecordingsAndTheWayAlong() = use(FakeApp(offRoad = FakeOffRoad(OffRoadSamples.recordings))) {
        act.tap("Einstellungen")
        act.tap("Datenschutz")
        act.tap("Alle Fahrten löschen")
        act.tap("Löschen", last = true)
        assertEquals(listOf("delete all", "new way"), app.offRoad!!.calls)
        assertEquals(0, app.trips.trips.value.size + app.offRoad.recordings.value.size)
    }
}
