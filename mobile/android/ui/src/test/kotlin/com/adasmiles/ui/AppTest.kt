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
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.ui.accident.TakePhoto
import com.adasmiles.ui.sample.FakeApp
import com.adasmiles.ui.sample.Samples
import com.adasmiles.ui.welcome.TERMS_VERSION
import kotlin.math.abs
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
            assertEquals(listOf("export PDF"), app.trips.calls)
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
        act.tap("Abbrechen")
        assertEquals(1, app.accidents.list.value.size)
        act.tap("Bericht löschen")
        act.tap("Löschen")
        assertEquals(listOf("delete"), app.accidents.calls)
        hides("Deine Berichte")
        shows("Unfallhilfe starten")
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
}
