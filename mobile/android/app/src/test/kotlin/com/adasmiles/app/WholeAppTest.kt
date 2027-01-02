package com.adasmiles.app

import android.Manifest
import android.bluetooth.BluetoothClass
import android.bluetooth.BluetoothManager
import android.content.Intent
import android.graphics.Bitmap
import android.location.Location
import android.location.LocationManager
import android.media.AudioManager
import android.net.Uri
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import android.provider.Settings.Global
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.v2.createEmptyComposeRule
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTextInput
import androidx.core.content.IntentCompat
import androidx.test.core.app.ApplicationProvider
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.Sending
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.WayBack
import com.adasmiles.contracts.WayBackState
import com.adasmiles.drive.DriveService
import java.io.File
import java.time.Duration
import java.util.UUID
import java.util.zip.ZipInputStream
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.android.controller.ActivityController
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import org.robolectric.annotation.Implementation
import org.robolectric.annotation.Implements
import org.robolectric.shadows.ShadowGLSurfaceView
import org.robolectric.util.ReflectionHelpers
import org.robolectric.util.ReflectionHelpers.ClassParameter

/**
 * The real app from the first start to a saved trip: real screens, services, database and C++ engine.
 * Only the phone around it is replaced. Needs the engine for the desktop, see EngineTest in :native.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], application = MilesApplication::class, qualifiers = "de-rDE-w393dp-h852dp-port-night-xhdpi",
    shadows = [WholeAppTest.StillScene::class], instrumentedPackages = ["com.adasmiles.app"])
class WholeAppTest {
    /** There is no OpenGL here, and a view that asks for the next picture in every picture never lets the test rest. */
    @Implements(className = "com.adasmiles.app.SceneSurfaceView", isInAndroidSdk = false)
    class StillScene : ShadowGLSurfaceView() {
        @Implementation fun start() = Unit
        @Implementation fun stop() = Unit
    }

    @get:Rule val rule = createEmptyComposeRule()
    private val phone = ApplicationProvider.getApplicationContext<MilesApplication>()
    private var activity: ActivityController<MainActivity>? = null

    private val services get() = phone.services
    private val state get() = services.controller.state.value

    private fun open() {
        assumeTrue("libmiles.so for the desktop was not given", System.getProperty("miles.desktop") != null)
        Global.putFloat(phone.contentResolver, Global.ANIMATOR_DURATION_SCALE, 0f)
        activity = Robolectric.buildActivity(MainActivity::class.java).setup()
        assertEquals("the volume keys turn the warnings", AudioManager.STREAM_MUSIC, activity!!.get().volumeControlStream)
        pass(500)
    }

    @After fun end() { activity?.pause()?.stop()?.destroy() }

    private fun nodes(text: String, part: Boolean = false) = rule.onAllNodes(hasText(text, substring = part) or hasContentDescription(text, substring = part))
    private fun shown(text: String, part: Boolean = false) = nodes(text, part).fetchSemanticsNodes().isNotEmpty()

    /** Phone time goes on while the other threads work. */
    private fun pass(millis: Int, real: Long = 3) = repeat(millis / 50) {
        Thread.sleep(real)
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(50))
    }

    private fun until(what: String, seconds: Int = 20, done: () -> Boolean) {
        repeat(seconds * 20) {
            if (done()) return
            pass(50, real = 20)
        }
        val texts = rule.onAllNodes(hasText("", substring = true)).fetchSemanticsNodes().map { n -> n.config.toList().filter { it.key.name == "Text" }.map { it.value } }
        throw AssertionError("not reached: $what; shown: $texts")
    }

    private fun tap(text: String) {
        until("\"$text\"") { shown(text) }
        val button = rule.onAllNodes((hasText(text) or hasContentDescription(text)) and hasClickAction())[0]
        runCatching { button.performScrollTo() }
        button.performSemanticsAction(SemanticsActions.OnClick)
        rule.waitForIdle()
    }

    private fun back() {
        activity!!.get().onBackPressedDispatcher.onBackPressed()
        rule.waitForIdle()
    }

    private fun firstStart() {
        shadowOf(phone).grantPermissions(Manifest.permission.CAMERA, Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION,
            Manifest.permission.POST_NOTIFICATIONS)
        open()
        repeat(3) { tap("Weiter") }
        tap("Ich habe das verstanden. Ich fahre und bin verantwortlich.")
        tap("Zustimmen und weiter")
        // What is allowed already is not asked for.
        until("the car") { rule.onAllNodes(hasSetTextAction()).fetchSemanticsNodes().isNotEmpty() || shown("Jetzt nicht") }
        if (shown("Jetzt nicht")) tap("Jetzt nicht")
        until("the car") { rule.onAllNodes(hasSetTextAction()).fetchSemanticsNodes().isNotEmpty() }
        rule.onAllNodes(hasSetTextAction())[0].performTextInput("golf")
        tap("VW Golf VII 1.4 TSI")
        until("measures") { shown("Drei Maße") }
        tap("Weiter")
    }

    /** One story in one test, because the services live as long as the process. */
    @Test fun `from the first start to a saved trip`() {
        firstStart()
        demo()
        pages()
        secondPhone()
        accident()
        drive()
        thereAndBack()
    }

    private fun demo() {
        tap("Demofahrt")
        until("the demo") { state.phase == DrivePhase.DEMO && (state.reading?.speed ?: 0f) > 5f }
        assertTrue(state.reading!!.demo)
        until("the speed on the screen") { (5..200).any { shown("$it") } }
        assertNotNull("3D view", services.scene.value)
        until("a part of the way", 60) { state.trip.distanceM > 800 }
        services.controller.stop()
        until("what the demo showed") { shown("Nichts davon war echt", part = true) }
        back()
        until("home") { shown("Fahrt starten") }
        assertTrue("kept as a demo", runBlocking { services.trips.trips.first() }.all { it.demo })
    }

    private fun pages() {
        for ((tab, mark) in listOf("Fahrten" to "Alle", "Auto" to "Golf VII 1.4 TSI", "Einstellungen" to "Anzeige")) { tap(tab); until(mark) { shown(mark, part = true) } }
        tap("Warnungen")
        tap("Pause")
        until("the setting is kept") { !services.settings.settings.value.remindBreak }
        back()
        for (page in listOf("Datenschutz", "Über die App")) {
            tap(page)
            until(page) { shown(page) && !shown("Anzeige") }
            back()
            until("settings") { shown("Anzeige") }
        }
    }

    private val linkThreads get() = Thread.getAllStackTraces().keys.map { it.name }.filter { it.startsWith("miles-link") }

    /** Set up as the phone in the holder, then used as the one on the dashboard. The other phone does not exist here. */
    private fun secondPhone() {
        val bluetooth = phone.getSystemService(BluetoothManager::class.java).adapter
        val pixel = bluetooth.getRemoteDevice("00:11:22:33:44:77")
        shadowOf(pixel).setName("Pixel 9")
        shadowOf(pixel).setBluetoothClass(ReflectionHelpers.callConstructor(BluetoothClass::class.java, ClassParameter.from(Int::class.javaPrimitiveType, BluetoothClass.Device.PHONE_SMART)))
        shadowOf(bluetooth).setBondedDevices(setOf(pixel))
        shadowOf(bluetooth).setEnabled(true)
        // The same socket for every call: closed already, so nobody ever answers.
        pixel.createRfcommSocketToServiceRecord(UUID(0, 0)).close()
        tap("Zweites Handy")
        until("the question") { shown("Bluetooth ist noch nicht erlaubt") }
        assertFalse(services.settings.settings.value.secondPhone)
        shadowOf(phone).grantPermissions(Manifest.permission.BLUETOOTH_CONNECT)
        activity!!.pause().resume()
        tap("An ein zweites Handy senden")
        until("ready to send") { shown("Beginnt mit der nächsten Fahrt") }
        assertEquals("nothing runs before the drive", emptyList<String>(), linkThreads)
        tap("Pixel 9")
        until("looking for the other phone") { shown("Verbindung wird aufgebaut") && "miles-link-receive" in linkThreads }
        back()
        until("the page again") { shown("Handys koppeln") && linkThreads.isEmpty() }
        back()
    }

    private fun accident() {
        tap("Fahren")
        tap("Unfallhilfe")
        tap("Unfallhilfe starten")
        tap("Alle sind in Sicherheit")
        tap("Nein")
        tap("Zum Bericht")
        until("the report") { shown("Dein Bericht") }
        val report = runBlocking { services.accidents.reports.first() }.single()
        assertEquals(false, report.injured)
        assertTrue(report.ownCar, "Golf" in report.ownCar)
        until("it is on the disk") { File(phone.noBackupFilesDir, "accidents/${report.id}/report.json").exists() }
        val photo = File(phone.cacheDir, "photo.jpg").apply { outputStream().use { Bitmap.createBitmap(64, 48, Bitmap.Config.ARGB_8888).compress(Bitmap.CompressFormat.JPEG, 90, it) } }
        assertEquals("a photo for the screen", 32, runBlocking { phone.deps.views.picture(photo.path, 32) }?.width)
        repeat(2) { back() }
        until("home") { shown("Fahrt starten") }
    }

    /** In the middle of a drive, as the driver does it. */
    private fun offRoad(on: Boolean) {
        runBlocking { services.settings.update { it.copy(offRoad = on) } }
        until("off-road: $on") { (state.offRoad != null) == on }
    }

    private fun drive() {
        services.settings.settings.value.let { runBlocking { services.settings.update { it.copy(savePlaces = false) } } }
        val gps = phone.getSystemService(LocationManager::class.java)
        shadowOf(gps).setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        tap("Fahren")
        startDriving()
        // The trial of the chips has its own service.
        assertTrue(generateSequence { shadowOf(phone).nextStartedService }.any { it.component?.className == DriveService::class.java.name })
        val service = Robolectric.buildService(DriveService::class.java, Intent("com.adasmiles.drive.action.START")).create().startCommand(0, 1)
        until("driving", 60) { state.phase == DrivePhase.DRIVING }
        assertFalse("the bundled networks load", Problem.MODEL_FAILED in state.problems)
        for (second in 0 until 90) {
            val now = System.currentTimeMillis()
            shadowOf(gps).simulateLocation(Location(LocationManager.GPS_PROVIDER).apply {
                latitude = 50.7 + second * 20 / 111_195.0; longitude = 7.1; altitude = 60.0
                speed = 20f; speedAccuracyMetersPerSecond = 0.3f; bearing = 0f; bearingAccuracyDegrees = 1f; accuracy = 4f; verticalAccuracyMeters = 5f
                time = now; elapsedRealtimeNanos = android.os.SystemClock.elapsedRealtimeNanos()
            })
            if (second == 30) offRoad(true)
            if (second == 60) offRoad(false)
            pass(1000)
            if (second == 58) {
                assertEquals("where the car is, off the road too", PlaceSource.GPS, state.offRoad!!.place)
                assertNotNull("from 50.7 degrees north the sun sets every day", state.offRoad!!.sunset)
                assertEquals("speed", 20f, state.reading!!.speed!!, 1f)
            }
        }
        assertEquals("speed", 20f, state.reading!!.speed!!, 1f)
        assertTrue("72 km/h on the screen", shown("72") || shown("71") || shown("73"))
        assertTrue("no camera here, and the driver is told", Problem.CAMERA_FAILED in state.problems || Problem.CAMERA_BUSY in state.problems)
        assertEquals("open for a second phone", Sending.Waiting, services.secondPhone.sending.value)
        assertTrue("miles-link-send" in linkThreads)
        val way = state.trip.distanceM
        assertEquals("distance", 1780.0, way, 60.0)
        services.controller.stop()
        until("the end") { state.phase == DrivePhase.IDLE }
        // Unlike a phone, the Bluetooth of the test goes on waiting after it is closed. Woken up, only a sender that still wants to send stays.
        until("nothing is sent after it") {
            Thread.getAllStackTraces().keys.filter { it.name.startsWith("miles-link") }.onEach { it.interrupt() }.isEmpty()
        }
        val trip = runBlocking { services.trips.trips.first() }.single { !it.demo }
        assertEquals(state.finishedTrip, trip.id)
        assertEquals(way, trip.totals.distanceM, 60.0)
        assertEquals("places are not kept", 0, File(phone.noBackupFilesDir, "way").list().orEmpty().size)
        assertTrue("it cost something", trip.totals.cost > 0.05)
        until("the summary") { shown("In 3D ansehen") }
        val replay = runBlocking { phone.deps.views.openReplay(checkNotNull(trip.file) { "no recording" }) }!!
        replay.use { assertEquals(20f, it.reading(it.length / 2)!!.speed!!, 1f) }
        service.destroy()
    }

    private fun startDriving() {
        tap("Fahrt starten")
        until("start") { state.phase == DrivePhase.STARTING }
    }

    /** Off the road: out on an invented track, home along it, and a recording that is shared and deleted. */
    private fun thereAndBack() {
        back()
        tap("Einstellungen")
        tap("Gelände-Modus")
        until("what it cannot do") { shown("nicht zuverlässig", part = true) }
        tap("Einschalten")
        // Looking at the screen is what lets its own work go on in a test, so this comes first.
        until("switched on") { shown("Deine eigene Grenze. Die App weiß nicht, wann dein Auto kippt.") && services.settings.settings.value.offRoad }
        // Otherwise the way would be gone with the drive.
        runBlocking { services.settings.update { it.copy(savePlaces = true) } }
        val car = MadeUpDrive(phone)
        fun go(seconds: Double, speed: Double, lean: Double = 0.0, turn: () -> Double = { 0.0 }) = repeat((seconds * 20).toInt()) { pass(50); car.step(speed, turn(), lean) }
        fun rough() = state.offRoad!!
        tap("Fahren")
        startDriving()
        val service = Robolectric.buildService(DriveService::class.java, Intent("com.adasmiles.drive.action.START")).create().startCommand(0, 2)
        until("driving", 60) { state.phase == DrivePhase.DRIVING && state.offRoad != null }

        // Standing: this is level, and the recording begins.
        go(4.0, 0.0)
        until("it can be set to zero") { car.step(0.0, 0.0); rough().canZero }
        tap("Auf null"); tap("Auf null setzen")
        go(1.0, 0.0)
        assertTrue("level", rough().zeroed)
        assertEquals(0f, rough().side!!, 0.5f); assertEquals(0f, rough().nose!!, 0.5f)
        tap("Aufnahme")
        until("whom it concerns") { shown("Gesichter, Kennzeichen", part = true) }
        tap("Aufnahme starten")
        go(1.0, 0.0)
        assertEquals(RecorderMode.RUNNING, rough().recorder.mode)

        // Out: straight on, right, straight on across a slope, left, straight on.
        go(18.0, 5.0)
        go(6.0, 5.0) { 15.0 }
        go(16.0, 5.0, lean = 12.0)
        assertEquals("leans to the right", 12f, rough().side!!, 2f)
        assertTrue("so the screen says it", (10..14).any { shown("$it Grad nach rechts geneigt") })
        go(6.0, 5.0) { -15.0 }
        go(14.0, 5.0)
        assertEquals(PlaceSource.GPS, rough().place)
        assertEquals("metres out", 295f, rough().way.recorded, 20f)
        assertEquals("nobody goes back yet", WayBackState.FORWARD, rough().way.state)

        // The same track home.
        val out = car.track()
        tap("Rückweg")
        go(2.0, 3.0) { car.homeward(out) }
        assertTrue(rough().way.goingBack)
        val seen = mutableListOf<WayBack>()
        while (car.fromStart > 3 && seen.size < 200) { go(1.0, 4.0) { car.homeward(out) }; seen += rough().way }
        go(3.0, 0.0)
        val following = seen.filter { it.state == WayBackState.ON_WAY }
        assertTrue("most of the time on the way: ${seen.map { it.state }}", following.size > seen.size * 0.8)
        val left = following.mapNotNull { it.left }
        assertTrue("less and less to go: $left", left.first() > 230 && left.last() < 30 && left.zipWithNext().all { (a, b) -> b < a + 3 })
        val bends = following.filter { (it.bendIn ?: 999f) < 30 }.mapNotNull { it.bend }
        // In the middle of a bend only the rest of it is told.
        assertTrue("first to the right, then to the left: $bends", bends.first() > 70 && bends.min() < -70 && bends.zipWithNext().count { (a, b) -> a * b < 0 } == 1)
        assertTrue("the arrow points along the way: ${following.map { it.arrow }}", following.drop(8).mapNotNull { it.arrow }.all { kotlin.math.abs(it) < 60 })
        assertEquals("$seen", WayBackState.ARRIVED, rough().way.state)
        until("at the start") { car.step(0.0, 0.0); shown("Am Start", part = true) }
        assertTrue("the picture of the way", services.offRoad.way()!!.let { w -> w.x.size > 50 && w.home.any { it } })

        // A new way begins here, and the recording ends.
        tap("Neuer Weg"); until("the question") { shown("Neuen Weg beginnen?") }
        rule.onAllNodes(hasText("Neuer Weg") and hasClickAction()).let { it[it.fetchSemanticsNodes().size - 1].performSemanticsAction(SemanticsActions.OnClick) }
        until("nothing recorded") { car.step(0.0, 0.0); rough().way.run { recorded < 5 && !goingBack } }
        assertEquals("the recording went on all the time", RecorderMode.RUNNING, rough().recorder.mode)
        tap("Aufnahme")
        until("the recording has ended") { rough().recorder.mode == RecorderMode.OFF && runBlocking { services.offRoad.recordings.first() }.isNotEmpty() }
        go(20.0, 5.0)
        services.controller.stop()
        until("the end") { state.phase == DrivePhase.IDLE }
        service.destroy()
        assertTrue("the way waits for the next drive", File(phone.noBackupFilesDir, "way").list().orEmpty().isNotEmpty())
        recordings()
        runBlocking { services.trips.deleteAll() }
        until("no trace of the way") { File(phone.noBackupFilesDir, "way").list().orEmpty().isEmpty() }
    }

    private fun recordings() {
        val made = runBlocking { services.offRoad.recordings.first() }.single()
        assertTrue("$made", made.seconds in 100..250 && made.bytes > 500_000)
        until("the summary") { shown("In 3D ansehen") }
        back()
        tap("Einstellungen")
        tap("Aufnahmen")
        until("one recording") { shown("1 Aufnahme", part = true) }
        while (shadowOf(phone).nextStartedActivity != null) Unit
        tap("Teilen")
        var sheet: Intent? = null
        until("the share sheet") { sheet = shadowOf(phone).nextStartedActivity; sheet != null }
        val send = IntentCompat.getParcelableExtra(sheet!!, Intent.EXTRA_INTENT, Intent::class.java)!!
        assertEquals("application/zip", send.type)
        val address = IntentCompat.getParcelableExtra(send, Intent.EXTRA_STREAM, Uri::class.java)!!
        assertEquals("the other app may read this one thing", address to true, send.clipData!!.getItemAt(0).uri to (send.flags and Intent.FLAG_GRANT_READ_URI_PERMISSION != 0))
        val size = phone.contentResolver.query(address, arrayOf(OpenableColumns.SIZE), null, null, null)!!.use { it.moveToFirst(); it.getLong(0) }
        val zip = phone.contentResolver.openFileDescriptor(address, "r")!!
        until("all of it was written") { zip.statSize == size }
        val files = ZipInputStream(ParcelFileDescriptor.AutoCloseInputStream(zip)).use { zip -> generateSequence { zip.nextEntry }.associate { it.name.substringAfterLast('/') to zip.readBytes() } }
        assertTrue("${files.keys}", files.keys.containsAll(listOf("info.json", "accel.csv", "gyro.csv", "gps.csv")))
        assertTrue("every sample of more than 100 seconds", files.getValue("gyro.csv").count { it == '\n'.code.toByte() } > 10_000)
        tap("Löschen")
        until("the question") { shown("Diese Aufnahme löschen?") }
        rule.onAllNodes(hasText("Löschen") and hasClickAction()).let { it[it.fetchSemanticsNodes().size - 1].performSemanticsAction(SemanticsActions.OnClick) }
        until("nothing left") { shown("Keine Aufnahmen") }
        assertEquals(0, File(phone.noBackupFilesDir, "offroad").list().orEmpty().size)
        back()
    }
}
