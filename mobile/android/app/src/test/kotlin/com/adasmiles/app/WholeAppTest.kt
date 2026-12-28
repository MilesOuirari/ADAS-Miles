package com.adasmiles.app

import android.Manifest
import android.bluetooth.BluetoothClass
import android.bluetooth.BluetoothManager
import android.content.Intent
import android.graphics.Bitmap
import android.location.Location
import android.location.LocationManager
import android.media.AudioManager
import android.os.Looper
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
import androidx.test.core.app.ApplicationProvider
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Sending
import com.adasmiles.contracts.Settings
import com.adasmiles.drive.DriveService
import java.io.File
import java.time.Duration
import java.util.UUID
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

    private fun drive() {
        services.settings.settings.value.let { runBlocking { services.settings.update { it.copy(savePlaces = false) } } }
        val gps = phone.getSystemService(LocationManager::class.java)
        shadowOf(gps).setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        tap("Fahren")
        tap("Fahrt starten")
        until("start") { state.phase == DrivePhase.STARTING }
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
            pass(1000)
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
        assertTrue("it cost something", trip.totals.cost > 0.05)
        until("the summary") { shown("In 3D ansehen") }
        val replay = runBlocking { phone.deps.views.openReplay(checkNotNull(trip.file) { "no recording" }) }!!
        replay.use { assertEquals(20f, it.reading(it.length / 2)!!.speed!!, 1f) }
        service.destroy()
    }
}
