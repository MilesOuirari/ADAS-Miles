package com.adasmiles.drive

import android.Manifest
import android.app.Application
import android.app.Notification
import android.app.NotificationManager
import android.hardware.Sensor
import android.hardware.SensorManager
import android.location.LocationManager
import android.os.PowerManager
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.drive.alerts.Tone
import com.adasmiles.drive.camera.CameraPicture
import com.adasmiles.drive.camera.testFrame
import com.adasmiles.drive.car.CarBluetooth
import com.adasmiles.drive.car.CarEvent
import com.adasmiles.drive.incident.Incidents
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.drive.offroad.FakeRecorder
import com.adasmiles.drive.storage.CarStore
import com.adasmiles.drive.storage.MilesDatabase
import com.adasmiles.drive.storage.TripFiles
import com.adasmiles.drive.storage.TripStore
import com.adasmiles.drive.storage.preferences
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.Shadows.shadowOf
import org.robolectric.android.controller.ServiceController
import org.robolectric.shadows.SensorEventBuilder
import org.robolectric.shadows.ShadowPowerManager
import org.robolectric.shadows.ShadowSensor
import java.io.File
import java.util.concurrent.CopyOnWriteArrayList

/** Whole drives from start to saved trip; only camera, sound, networks and the C++ engine are replaced. */
@RunWith(AndroidJUnit4::class)
class DriveControlTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val steps = Steps()
    private val db = MilesDatabase.open(app, null)
    private var free = 1_000_000_000L
    private val files = TripFiles(File(app.noBackupFilesDir, "trips"), "miles") { free }
    private val settings = MutableStateFlow(Settings())
    private var found = ModelPaths(listOf("small", "large"), "signs")
    private var measured: (String) -> Float? = { null }
    private var models: () -> ModelPaths = { found }
    private var slowAddress: CompletableDeferred<Unit>? = null
    private val engines = mutableListOf<FakeEngine>()
    private val cameras = mutableListOf<FakeCamera>()
    private val speakers = mutableListOf<FakeSpeaker>()
    private val demos = mutableListOf<FakeDemo>()
    private var places = 0
    private var prepare: FakeEngine.() -> Unit = {}
    private var visible = true
    /** Critical readings and the thread that found them. */
    private val passedOn = CopyOnWriteArrayList<Pair<Reading, Thread>>()
    private lateinit var control: DriveControl
    private lateinit var trips: TripStore

    private val engine get() = engines.last()
    private val camera get() = cameras.last()
    private val state get() = control.state.value

    @Before fun build() {
        shadowOf(app).grantPermissions(Manifest.permission.CAMERA, Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.POST_NOTIFICATIONS)
        shadowOf(app.getSystemService(LocationManager::class.java)).setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        trips = TripStore(app, db, files, { _, _ -> slowAddress?.await(); places++; "Dorf" }, { from, to, _ -> File(to).writeText(File(from).readText() + " without places"); true }, steps.millis)
        val parts = DriveParts(
            app, recorder = { FakeRecorder() }, engine = { FakeEngine(steps).apply(prepare).also { engines += it } }, demo = { FakeDemo().also { demos += it } },
            camera = { _, turn, onFrame -> FakeCamera(turn, onFrame).also { cameras += it } },
            speaker = { FakeSpeaker().also { speakers += it } }, encoder = { _, _ -> error("no video chip") },
            models = { models() }, measured = { measured(it) }, nanos = steps.nanos, millis = steps.millis, pause = steps.pause,
        )
        val stores = DriveStores(trips, files, Incidents(app, db.incidents(), TripFiles(File(app.noBackupFilesDir, "incidents"), "mp4")),
            PhoneMemory(preferences(app, "phone${System.nanoTime()}", scope)), settings, Notifications(app))
        control = DriveControl(parts, stores, CarStore(db.cars(), db.trips(), scope, "My car"), scope, CameraPicture(), { visible }, { passedOn += it to Thread.currentThread() })
    }

    @After fun close() { scope.cancel(); db.close(); ShadowPowerManager.clearWakeLocks() }

    private var service: ServiceController<DriveService> = Robolectric.buildService(DriveService::class.java)

    /** What Android does after startService(). */
    private fun drive() {
        control.start()
        assertEquals(DrivePhase.STARTING, state.phase)
        service = Robolectric.buildService(DriveService::class.java)
        control.serviceReady(service.get())
        steps.until("driving") { state.phase == DrivePhase.DRIVING }
    }

    private fun move(speed: Float, seconds: Int, change: Reading.() -> Reading = { this }) {
        engine.now = Reading(0.0, speed = speed, gpsOk = true, latitude = 48.1, longitude = 11.5, fps = 15f, latencyMs = 60f).change()
        steps.run(seconds * 20)
    }

    private fun ended() = steps.until("idle") { state.phase == DrivePhase.IDLE }
    private fun trip() = runBlocking { trips.trips.first() }
    private fun shownText() = shadowOf(app.getSystemService(NotificationManager::class.java)).getNotification(Notifications.DRIVE_ID)
        ?.extras?.getCharSequence(Notification.EXTRA_TEXT)?.toString()
    /** Title of the notification that starts a drive with a tap. */
    private fun offered() = shadowOf(app.getSystemService(NotificationManager::class.java)).getNotification(Notifications.OFFER_ID)
        ?.extras?.getCharSequence(Notification.EXTRA_TITLE)?.toString()

    private fun stand(seconds: Int, sight: Sight = Sight.GOOD) {
        engine.now = Reading(0.0, speed = 0f, gpsOk = true, latitude = 48.1, longitude = 11.5, sight = sight)
        steps.pass(seconds) { state.phase == DrivePhase.DRIVING }
    }

    private fun standStill(seconds: Int) { stand(seconds); ended() }

    @Test fun `a drive from start to saved trip`() {
        drive()
        assertEquals("large", engine.calls.first { it.startsWith("start:") }.substringAfter(':'))
        move(20f, 60)
        steps.until("camera") { camera.isOpen }
        assertEquals(1200.0, state.trip.distanceM, 30.0)
        assertEquals(20f, state.reading!!.speed!!, 0f)
        assertTrue(ShadowPowerManager.getLatestWakeLock().isHeld)
        control.stop()
        ended()
        assertFalse(camera.isOpen)
        assertFalse(speakers.last().isOpen)
        assertEquals(listOf("stopTrip", "close"), engine.calls.takeLast(2))
        assertNull(state.reading)
        val t = trip().single()
        assertEquals(t.id, state.finishedTrip)
        assertEquals(1200.0, t.totals.distanceM, 30.0)
        assertEquals("My car", runBlocking { db.cars().get(t.carId) }!!.name)
        assertNotNull(t.file)
        steps.until("logbook and address") { runBlocking { db.logbook().latest(t.id) != null && trips.trip(t.id).first()!!.endPlace == "Dorf" } }
        steps.until("processor may sleep") { !ShadowPowerManager.getLatestWakeLock().isHeld }
        steps.until("service ends") { shadowOf(service.get()).isStoppedBySelf }
        control.finishedTripSeen()
        assertNull(state.finishedTrip)
    }

    @Test fun `starting twice makes one drive, stopping twice is harmless`() {
        drive()
        control.start()
        control.serviceReady(service.get())
        move(20f, 2)
        assertEquals(1, engines.size)
        control.stop(); control.stop()
        ended()
        control.stop()
        assertEquals(DrivePhase.IDLE, state.phase)
        drive()
        assertEquals("a second drive has its own engine", 2, engines.size)
    }

    @Test fun `without any permission nothing starts and the reason is shown`() {
        shadowOf(app).denyPermissions(Manifest.permission.CAMERA, Manifest.permission.ACCESS_FINE_LOCATION)
        control.start()
        assertEquals(DrivePhase.IDLE, state.phase)
        assertTrue(state.problems.containsAll(listOf(Problem.NO_CAMERA_PERMISSION, Problem.NO_LOCATION_PERMISSION)))
        assertNull(shadowOf(app).nextStartedService)
    }

    @Test fun `from the background nothing starts`() {
        visible = false
        control.start()
        assertEquals(DrivePhase.IDLE, state.phase)
        assertNull(shadowOf(app).nextStartedService)
    }

    @Test fun `a start Android refuses ends in idle`() {
        control.start()
        control.serviceRefused()
        assertEquals(DrivePhase.IDLE, state.phase)
    }

    @Test fun `without camera permission speed and trip work, later the camera joins`() {
        shadowOf(app).denyPermissions(Manifest.permission.CAMERA)
        drive()
        move(20f, 30)
        assertTrue(cameras.last().opened == 0)
        assertTrue(Problem.NO_CAMERA_PERMISSION in state.problems)
        assertEquals(app.getString(R.string.drive_no_camera_text), shownText())
        shadowOf(app).grantPermissions(Manifest.permission.CAMERA)
        control.refresh()
        move(20f, 2)
        steps.until("camera") { camera.isOpen }
        assertFalse(Problem.NO_CAMERA_PERMISSION in state.problems)
        assertEquals(app.getString(R.string.drive_running_text), shownText())
    }

    @Test fun `parking ends the drive where the car stopped`() {
        drive()
        move(20f, 60)
        val stopped = steps.millis()
        standStill(3000)
        assertEquals("the step that ends the drive is the last one", 45 * 60.0, (steps.millis() - stopped) / 1000.0, 5.0)
        val t = trip().single()
        assertEquals(stopped.toDouble(), t.endMillis.toDouble(), 2000.0)
        assertTrue("standing time is cut off: ${t.totals.standingS}", t.totals.standingS < 5)
    }

    /** In a closed road nobody looks at the phone when the traffic moves off again. */
    @Test fun `after a long stop the drive goes on by itself`() {
        settings.value = Settings(vibration = false)
        drive()
        move(20f, 60)
        steps.until("camera") { camera.isOpen }
        stand(290)
        assertTrue("an ordinary jam changes nothing", camera.isOpen)
        stand(20)
        steps.until("camera rests") { !camera.isOpen }
        assertEquals(app.getString(R.string.drive_waiting_text), shownText())
        assertTrue(state.waiting)
        assertFalse("the heat is not to blame", Problem.TOO_HOT in state.problems)
        val resting = state.trip
        stand(38 * 60, Sight.BLIND)
        assertEquals("still the same drive", DrivePhase.DRIVING, state.phase)
        assertEquals("nobody knows whether the engine runs", resting.energy, state.trip.energy, 0.0)
        assertEquals("nothing to hear, nothing to tap", 0, speakers.last().played.size)
        assertNull(offered())
        move(4f, 2) { copy(sight = Sight.BLIND) }
        steps.until("camera again") { camera.isOpen }
        assertFalse(state.waiting)
        assertEquals(app.getString(R.string.drive_running_text), shownText())
        move(20f, 60)
        control.stop()
        ended()
        val t = trip().single()
        assertEquals("one trip", 2400.0, t.totals.distanceM, 60.0)
        assertEquals(steps.millis().toDouble(), t.endMillis.toDouble(), 2000.0)
        assertEquals("the stop belongs to it", 43 * 60.0, t.totals.standingS, 60.0)
        assertEquals(1, engines.size)
    }

    @Test fun `a stop in a tunnel adds no way`() {
        drive()
        move(20f, 60)
        engine.now = engine.now.copy(speed = 0f, gpsOk = false)
        steps.pass(500) { state.phase == DrivePhase.DRIVING }
        assertTrue(state.waiting)
        val before = state.trip.distanceM
        move(3f, 2) { copy(gpsOk = false) }
        assertFalse(state.waiting)
        assertEquals(before + 6, state.trip.distanceM, 4.0)
    }

    @Test fun `when a waiting drive ends, nothing starts again for a moment`() {
        slowAddress = CompletableDeferred()
        drive()
        move(20f, 60)
        steps.until("camera") { camera.isOpen }
        standStill(3000)
        assertEquals("the camera stays closed", 1, camera.opened)
        assertEquals("no word of warnings that are on", app.getString(R.string.drive_saving_text), shownText())
    }

    @Test fun `whoever ends a waiting drive has arrived where the car stopped`() {
        drive()
        move(20f, 60)
        val stopped = steps.millis()
        stand(600)
        control.stop()
        ended()
        assertEquals(stopped.toDouble(), trip().single().endMillis.toDouble(), 2000.0)
        assertNull("who pressed the button knows it", offered())
    }

    @Test fun `a drive that ends by itself says so and can go on with a tap`() {
        settings.value = Settings(vibration = false)
        drive()
        move(20f, 10)
        standStill(3000)
        assertEquals("heard while the phone is still in its holder", listOf(Tone.NOTE), speakers.last().played.map { it.tone })
        assertEquals(app.getString(R.string.drive_ended), offered())
        drive()
        assertNull("no longer true", offered())
        move(20f, 10)
        control.stop()
        ended()
        assertNull("who pressed the button knows it", offered())
        assertEquals(0, speakers.last().played.size)
    }

    /** What the accelerometer feels for a minute: the phone in its holder, or carried away in a pocket. */
    private fun feel(x: Float, y: Float, z: Float, steps: Float = 0f) {
        val manager = shadowOf(app.getSystemService(SensorManager::class.java))
        repeat(6000) { n ->
            val push = 1 + (if (n % 40 < 20) steps else -steps) / 9.8f
            felt += 10_000_000
            manager.sendSensorEventToListeners(SensorEventBuilder.newBuilder().setSensor(accelerometer).setTimestamp(felt).setValues(floatArrayOf(x * push, y * push, z * push)).build())
        }
    }
    private val accelerometer = ShadowSensor.newInstance(Sensor.TYPE_ACCELEROMETER)
    private var felt = 0L

    private fun radioOff() {
        steps.until("listening") { CarBluetooth.changes.subscriptionCount.value > 0 }
        CarBluetooth.changes.tryEmit(CarEvent("00:11:22:33:aa:bb", null, connected = false))
    }

    @Test fun `who switches the car off and leaves needs no such message`() {
        settings.value = Settings(autoStartDevice = "00:11:22:33:AA:BB")
        shadowOf(app.getSystemService(SensorManager::class.java)).addSensor(accelerometer)
        drive()
        feel(0f, 9.5f, 2.4f)
        move(20f, 10)
        radioOff()
        feel(3f, -9f, -2f, steps = 3f)
        standStill(60)
        assertEquals(0, speakers.last().played.size)
        assertNull(offered())
    }

    @Test fun `a radio switched off in a jam does not end the drive`() {
        settings.value = Settings(autoStartDevice = "00:11:22:33:AA:BB")
        shadowOf(app.getSystemService(SensorManager::class.java)).addSensor(accelerometer)
        drive()
        feel(0f, 9.5f, 2.4f)
        move(20f, 10)
        radioOff()
        stand(200)
        assertEquals(DrivePhase.DRIVING, state.phase)
        assertTrue("it still sees the street", camera.isOpen)
        move(20f, 10)
        assertEquals(DrivePhase.DRIVING, state.phase)
    }

    @Test fun `what the last drive did not see says nothing about the next`() {
        val covered = Reading(0.0, speed = 20f, gpsOk = true, fps = 15f, sight = Sight.BLIND)
        drive()
        move(20f, 3) { covered }
        control.stop()
        ended()
        prepare = { now = covered }
        drive()
        move(20f, 3) { covered }
        assertNotEquals("only for a moment", app.getString(R.string.drive_blind_text), shownText())
        move(20f, 3) { covered }
        assertEquals(app.getString(R.string.drive_blind_text), shownText())
    }

    @Test fun `the notification promises no warnings while there are none`() {
        fun shows(why: String, text: Int) = assertEquals(why, app.getString(text), shownText())
        drive()
        move(20f, 2)
        steps.until("camera") { camera.isOpen }
        camera.problem = Problem.CAMERA_BUSY
        move(20f, 2)
        shows("another app has the camera", R.string.drive_no_warnings_text)
        camera.problem = null
        move(20f, 2)
        shows("it is back", R.string.drive_running_text)
        move(20f, 3) { copy(sight = Sight.BLIND) }
        shows("only for a moment", R.string.drive_running_text)
        move(20f, 3) { copy(sight = Sight.BLIND) }
        shows("covered or lying flat", R.string.drive_blind_text)
        move(20f, 1)
        shows("sees again", R.string.drive_running_text)
        control.stop(); ended()
        found = ModelPaths(emptyList(), "")
        drive()
        move(20f, 2)
        shows("nothing that could recognise a car", R.string.drive_no_warnings_text)
    }

    @Test fun `a phone turned down to silence is a problem, unless the driver wants no sound`() {
        drive()
        move(20f, 2)
        assertFalse(Problem.SOUND_OFF in state.problems)
        speakers.last().muted = true
        move(20f, 2)
        assertTrue(Problem.SOUND_OFF in state.problems)
        settings.value = Settings(volume = 0f)
        move(20f, 2)
        assertTrue("an emergency has to be heard at the lowest setting too", Problem.SOUND_OFF in state.problems)
        settings.value = Settings(sound = false)
        move(20f, 2)
        assertFalse(Problem.SOUND_OFF in state.problems)
    }

    @Test fun `heat rests the camera, trip and speed go on`() {
        val power = app.getSystemService(PowerManager::class.java)
        drive()
        move(20f, 5)
        steps.until("camera") { camera.isOpen }
        shadowOf(power).setCurrentThermalStatus(PowerManager.THERMAL_STATUS_SEVERE)
        move(20f, 5)
        steps.until("camera rests") { !camera.isOpen }
        assertTrue(Problem.TOO_HOT in state.problems)
        assertEquals(0, engine.tier)
        assertEquals(app.getString(R.string.drive_hot_text), shownText())
        val before = state.trip.distanceM
        move(20f, 10)
        assertEquals(before + 200, state.trip.distanceM, 5.0)
        shadowOf(power).setCurrentThermalStatus(PowerManager.THERMAL_STATUS_NONE)
        move(20f, 130)
        steps.until("camera again") { camera.isOpen }
        assertFalse(Problem.TOO_HOT in state.problems)
    }

    @Test fun `without a model everything else works`() {
        found = ModelPaths(emptyList(), "")
        prepare = { loads = { false } }
        drive()
        move(20f, 20)
        assertTrue(Problem.MODEL_FAILED in state.problems)
        assertTrue(state.trip.distanceM > 300)
    }

    @Test fun `if the large model does not load the small one is used`() {
        prepare = { loads = { it == "small" } }
        drive()
        move(20f, 2)
        assertFalse(Problem.MODEL_FAILED in state.problems)
        assertEquals(listOf("start:large", "start:small"), engine.calls.filter { it.startsWith("start:") })
    }

    @Test fun `the networks for the street go along with the one for road users`() {
        val all = listOf("yolox_nano", "users", "users_large", "scene", "scene_large", "facing").map { "/m/$it.tflite" }
        found = ModelPaths(all.take(3), "signs", all)
        var look: Float? = 1f
        var large = 5f
        measured = { if ("facing" in it) look else if ("users_large" in it) large else 3f }
        fun nets() = engine.nets.let { n -> listOf(n.users, n.facing, n.scene).map { File(it).name.substringBefore('.') } + n.closerLooks }
        drive()
        assertEquals("a quick phone", listOf("users_large", "facing", "scene_large", 8), nets())
        control.stop(); ended()
        large = 13f
        look = 6f
        drive()
        assertEquals("others may work with large pictures only together", listOf("users", "facing", "scene", 2), nets())
        move(20f, 70)
        assertEquals(2 to 2, engine.tier to engine.street)
        control.stop(); ended()
        prepare = { loads = { "nano" in it } }
        drive()
        assertEquals("the smallest is left", listOf("yolox_nano", "facing", "scene", 2), nets())
        assertFalse(Problem.MODEL_FAILED in state.problems)
    }

    @Test fun `low power use is a wish and no reason for a smaller network`() {
        found = ModelPaths(listOf("/m/yolox_nano.tflite", "/m/users.tflite"), "signs")
        measured = { if ("nano" in it) 20f else 30f }
        settings.value = Settings(powerSaving = true)
        for (drive in 1..2) {
            drive()
            move(20f, 70)
            assertEquals("drive $drive", 0 to "/m/users.tflite", engine.tier to engine.nets.users)
            control.stop(); ended()
        }
    }

    @Test fun `a broken sign model does not cost the detector`() {
        prepare = { loads = { true }; signsLoad = false }
        drive()
        move(20f, 2)
        assertEquals("start:large", engine.calls.last { it.startsWith("start:") })
        assertTrue("the driver is told", Problem.MODEL_FAILED in state.problems)
    }

    @Test fun `a drive that cannot begin ends in idle`() {
        models = { throw IllegalStateException("broken installation") }
        control.start()
        control.serviceReady(service.get())
        ended()
        assertTrue("close" in engine.calls)
        steps.until("service ends") { shadowOf(service.get()).isStoppedBySelf }
        models = { found }
        drive()
    }

    @Test fun `a new drive does not wait for the addresses of the last one`() {
        val answer = CompletableDeferred<Unit>()
        slowAddress = answer
        drive(); move(20f, 30); control.stop(); ended()
        val first = service.get()
        drive()
        move(20f, 5)
        assertEquals(DrivePhase.DRIVING, state.phase)
        answer.complete(Unit)
        steps.until("logbook of the first") { runBlocking { db.logbook().all().size == 1 } }
        Thread.sleep(50)
        assertFalse("the second drive goes on", shadowOf(service.get()).isStoppedBySelf)
        assertFalse(first === service.get())
    }

    @Test fun `full storage records the trip without a replay`() {
        free = 10_000_000
        drive()
        move(20f, 20)
        assertTrue(Problem.STORAGE_FULL in state.problems)
        assertFalse("startTrip" in engine.calls)
        control.stop(); ended()
        assertNull(trip().single().file)
    }

    @Test fun `a full phone is a problem before the drive, if trips are wanted`() {
        control.refresh()
        assertFalse(Problem.STORAGE_FULL in state.problems)
        free = 10_000_000
        control.refresh()
        assertTrue(Problem.STORAGE_FULL in state.problems)
        settings.value = Settings(recordTrips = false)
        control.refresh()
        assertFalse(Problem.STORAGE_FULL in state.problems)
    }

    @Test fun `storage that fills up during the drive keeps what was recorded`() {
        drive()
        move(20f, 15)
        free = 10_000_000
        move(20f, 15)
        assertTrue("stopTrip" in engine.calls)
        assertTrue(Problem.STORAGE_FULL in state.problems)
        control.stop(); ended()
        assertNotNull(trip().single().file)
    }

    @Test fun `trips are only kept if wanted and worth it`() {
        settings.value = Settings(recordTrips = false)
        drive(); move(20f, 30); control.stop(); ended()
        assertFalse("startTrip" in engine.calls)
        assertNull(state.finishedTrip)
        settings.value = Settings()
        drive(); move(2f, 10); control.stop(); ended()
        assertEquals("20 m are no trip", 0, trip().size)
        assertEquals(0, files.folder.list()!!.size)
    }

    @Test fun `without saved places neither trip nor recording has any`() {
        settings.value = Settings(savePlaces = false)
        drive(); move(20f, 30); control.stop(); ended()
        val t = trip().single()
        assertEquals(listOf(null, null, null, null), listOf(t.startLat, t.startLon, t.endLat, t.endLon))
        assertEquals("recording without places", File(t.file!!).readText())
        assertEquals(0, places)
    }

    @Test fun `the trip so far survives if the app is killed`() {
        fun saved() = runBlocking { db.trips().unfinished().singleOrNull() }?.let { JSONObject(it.totals).optDouble("distanceM") } ?: 0.0
        drive()
        // Saving has a thread of its own: on a busy computer the drive is faster.
        for (second in 1..200) if (saved() < 400) { move(20f, 1); Thread.sleep(5) }
        // The process dies here: nothing is closed. The next start tidies up.
        val next = TripStore(app, db, files, { _, _ -> null }, { _, _, _ -> true }, steps.millis)
        runBlocking { next.tidy(90, true) }
        val t = runBlocking { next.trips.first() }.single()
        assertTrue("${t.totals.distanceM}", t.totals.distanceM >= 400)
        assertNotNull(t.file)
    }

    @Test fun `a warning from a picture sounds before anything else is done with it`() {
        drive()
        move(20f, 2)
        steps.until("camera") { camera.isOpen }
        assertTrue(passedOn.isEmpty())
        engine.now = engine.now.copy(alert = Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 5, 1))
        camera.onFrame(testFrame())
        assertEquals("without waiting for the next step", 1, speakers.last().played.size)
        // This is the thread of the camera here.
        val fromPicture = passedOn.filter { it.second === Thread.currentThread() }
        assertEquals("nor does the second phone", 5L, fromPicture.single().first.alert.serial)
        steps.run(20)
        assertEquals("once", 1, speakers.last().played.size)
        assertTrue("also from the steps in between", passedOn.size >= 20)
    }

    @Test fun `changed settings reach the engine during the drive`() {
        drive()
        settings.value = Settings(sensitivity = 1.3f)
        steps.until("configured") { "configure:1.3" in engine.calls }
    }

    @Test fun `camera only is shown, compared with GPS and ends at once`() {
        found = ModelPaths(listOf("small"), "signs", listOf("/m/road.tflite"))
        settings.value = Settings(cameraOnly = true)
        prepare = { pose = floatArrayOf(0.1f, 0f, 0f, 1.3f, 1f, 1f) }
        drive()
        assertTrue("cameraOnly:/m/road.tflite" in engine.calls)
        move(20f, 10) { copy(calibrated = true) }
        assertTrue(state.cameraOnly)
        assertNull("no GPS yet", state.gpsSpeed)
        assertFalse("sensors that take no part are not missed", Problem.NO_GYROSCOPE in state.problems)
        settings.value = Settings()
        steps.until("sensors again") { engine.calls.last { it.startsWith("cameraOnly") } == "cameraOnly:" }
        move(20f, 1)
        assertFalse(state.cameraOnly)
        control.stop(); ended()
    }

    @Test fun `the position found by the camera alone is not kept`() {
        found = ModelPaths(listOf("small"), "signs", listOf("/m/road.tflite"))
        settings.value = Settings(cameraOnly = true)
        prepare = { pose = floatArrayOf(0.1f, 0f, 0f, 1.3f, 1f, 1f) }
        drive()
        move(20f, 10) { copy(calibrated = true) }
        control.stop(); ended()
        drive()
        move(20f, 1)
        assertFalse("restorePose" in engine.calls)
    }

    @Test fun `camera only without its network is a problem and no claim`() {
        settings.value = Settings(cameraOnly = true)
        drive()
        move(20f, 2)
        assertFalse(state.cameraOnly)
        assertTrue(Problem.MODEL_FAILED in state.problems)
        found = ModelPaths(listOf("small"), "signs", listOf("/m/road.tflite"))
        prepare = { roadLoads = false }
        control.stop(); ended()
        drive()
        move(20f, 2)
        assertFalse(state.cameraOnly)
        assertTrue(Problem.MODEL_FAILED in state.problems)
    }

    @Test fun `mounting is remembered for the same car only`() {
        prepare = { pose = floatArrayOf(0.1f, 0f, 0f, 1.3f, 1f, 1f) }
        drive()
        assertFalse("restorePose" in engine.calls)
        move(20f, 10) { copy(calibrated = true) }
        control.stop(); ended()
        drive()
        steps.until("restored") { "restorePose" in engine.calls }
        control.stop(); ended()
        val other = runBlocking { CarStore(db.cars(), db.trips(), scope, "").run { save(CarProfile(name = "Other")).also { choose(it) } } }
        steps.until("car chosen") { runBlocking { db.cars().active().first()!!.id == other } }
        Thread.sleep(100)
        drive()
        move(20f, 1)
        assertFalse("restorePose" in engine.calls)
    }

    @Test fun `after two hours at the wheel a break is suggested once, short stops before count`() {
        // One hour and 55 minutes earlier today, ended five minutes ago.
        runBlocking {
            val now = steps.millis()
            trips.saveDemo(TripRecord(carId = 1, startMillis = now - 120 * 60_000L, endMillis = now - 5 * 60_000L, zoneId = "UTC", totals = TripTotals(distanceM = 9e4)), emptyList())
        }
        settings.value = Settings(vibration = false)
        drive()
        move(20f, 20)
        assertEquals(7200.0, state.restAfterS!!, 60.0)
        assertEquals(1, speakers.last().played.size)
        move(20f, 60)
        assertNull(state.restAfterS)
        assertEquals(1, speakers.last().played.size)
    }

    @Test fun `no reminder of a break if switched off`() {
        runBlocking {
            val now = steps.millis()
            trips.saveDemo(TripRecord(carId = 1, startMillis = now - 180 * 60_000L, endMillis = now - 60_000L, zoneId = "UTC", totals = TripTotals(distanceM = 9e4)), emptyList())
        }
        settings.value = Settings(remindBreak = false)
        drive()
        move(20f, 20)
        assertNull(state.restAfterS)
    }

    @Test fun `losing the service saves the trip`() {
        drive()
        move(20f, 30)
        control.serviceGone(service.get())
        ended()
        assertEquals(1, trip().size)
    }

    // Demo

    @Test fun `the demo needs no permission and no service`() {
        shadowOf(app).denyPermissions(Manifest.permission.CAMERA, Manifest.permission.ACCESS_FINE_LOCATION)
        control.startDemo()
        steps.until("demo") { state.phase == DrivePhase.DEMO && demos.isNotEmpty() }
        steps.run(600)
        assertTrue(state.reading!!.demo)
        assertEquals(1200.0, state.trip.distanceM, 30.0)
        control.stop()
        ended()
        assertTrue(demos.single().closed)
        val t = trip().single()
        assertTrue(t.demo)
        assertEquals(t.id, state.finishedTrip)
        assertEquals(0, runBlocking { db.logbook().all() }.size)
        assertNull(shadowOf(app).nextStartedService)
    }

    @Test fun `a real drive replaces the demo, leaving the app ends it`() {
        control.startDemo()
        steps.until("demo") { state.phase == DrivePhase.DEMO && demos.isNotEmpty() }
        control.start()
        steps.until("starting") { state.phase == DrivePhase.STARTING }
        assertTrue(demos.single().closed)
        control.serviceRefused()
        control.startDemo()
        steps.until("demo") { state.phase == DrivePhase.DEMO && demos.size == 2 }
        control.hidden()
        ended()
        assertEquals("a few seconds are not worth keeping", 0, trip().size)
    }

    @Test fun `leaving the app does not end a drive`() {
        drive()
        control.hidden()
        move(20f, 5)
        assertEquals(DrivePhase.DRIVING, state.phase)
    }
}
