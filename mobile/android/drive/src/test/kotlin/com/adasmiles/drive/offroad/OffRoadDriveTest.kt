package com.adasmiles.drive.offroad

import android.Manifest
import android.app.Application
import android.app.Notification
import android.app.NotificationManager
import android.hardware.Sensor
import android.hardware.SensorManager
import android.location.LocationManager
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.Settings
import com.adasmiles.drive.DriveControl
import com.adasmiles.drive.DriveParts
import com.adasmiles.drive.DriveService
import com.adasmiles.drive.DriveStores
import com.adasmiles.drive.FakeCamera
import com.adasmiles.drive.FakeDemo
import com.adasmiles.drive.FakeEngine
import com.adasmiles.drive.FakeSpeaker
import com.adasmiles.drive.Notifications
import com.adasmiles.drive.PhoneMemory
import com.adasmiles.drive.R
import com.adasmiles.drive.Steps
import com.adasmiles.drive.alerts.Tone
import com.adasmiles.drive.camera.CameraPicture
import com.adasmiles.drive.camera.testFrame
import com.adasmiles.drive.incident.Incidents
import com.adasmiles.drive.link.shared
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.drive.storage.CarStore
import com.adasmiles.drive.storage.MilesDatabase
import com.adasmiles.drive.storage.TripFiles
import com.adasmiles.drive.storage.TripStore
import com.adasmiles.drive.storage.preferences
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.Shadows.shadowOf
import org.robolectric.shadows.SensorEventBuilder
import org.robolectric.shadows.ShadowPowerManager
import org.robolectric.shadows.ShadowSensor
import java.io.File

/** Whole drives with the off-road mode; only camera, sound, recorder and the C++ engine are replaced. */
@RunWith(AndroidJUnit4::class)
class OffRoadDriveTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val steps = Steps()
    private val db = MilesDatabase.open(app, null)
    private val files = TripFiles(File(app.noBackupFilesDir, "trips"), "miles") { 1_000_000_000L }
    private val way = File(app.noBackupFilesDir, "way/way.bin")
    private val settings = MutableStateFlow(Settings())
    private val engines = mutableListOf<FakeEngine>()
    private val cameras = mutableListOf<FakeCamera>()
    private val recorders = mutableListOf<FakeRecorder>()
    private val speakers = mutableListOf<FakeSpeaker>()
    private val store = FakeRecordings()
    private lateinit var trips: TripStore
    private lateinit var control: DriveControl
    private lateinit var desk: OffRoadDesk
    private val engine get() = engines.last()
    private val core get() = engine.offRoad
    private val recorder get() = recorders.last()
    private val state get() = control.state.value
    private val accelerometer = ShadowSensor.newInstance(Sensor.TYPE_ACCELEROMETER)
    private val sensors get() = shadowOf(app.getSystemService(SensorManager::class.java))

    @Before fun build() {
        shadowOf(app).grantPermissions(Manifest.permission.CAMERA, Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.POST_NOTIFICATIONS)
        shadowOf(app.getSystemService(LocationManager::class.java)).setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        sensors.addSensor(accelerometer)
        val wayFile = WayFile(way.parentFile!!)
        trips = TripStore(app, db, files, { _, _ -> "Dorf" }, { _, _, _ -> true }, steps.millis).also { it.alsoDelete = { desk.newWay() } }
        val parts = DriveParts(
            app, engine = { FakeEngine(steps).also { engines += it } }, demo = { FakeDemo() }, camera = { _, turn, onFrame -> FakeCamera(turn, onFrame).also { cameras += it } },
            speaker = { FakeSpeaker().also { speakers += it } }, encoder = { _, _ -> error("no video chip") },
            models = { ModelPaths(listOf("small"), "signs", listOf("/m/road.tflite", "/m/ground.tflite")) }, measured = { null },
            nanos = steps.nanos, millis = steps.millis, pause = steps.pause, recorder = { FakeRecorder().also { recorders += it } },
        )
        val stores = DriveStores(trips, files, Incidents(app, db.incidents(), TripFiles(File(app.noBackupFilesDir, "incidents"), "mp4")),
            PhoneMemory(preferences(app, "phone${System.nanoTime()}", scope)), settings, Notifications(app), wayFile)
        control = DriveControl(parts, stores, CarStore(db.cars(), db.trips(), scope, "My car"), scope, CameraPicture(), { true })
        desk = OffRoadDesk(store, wayFile) { control.offRoad }
    }

    @After fun close() { scope.cancel(); db.close(); ShadowPowerManager.clearWakeLocks(); way.parentFile!!.deleteRecursively() }

    private fun drive() {
        control.start()
        control.serviceReady(Robolectric.buildService(DriveService::class.java).get())
        steps.until("driving") { state.phase == DrivePhase.DRIVING }
    }
    private fun move(seconds: Int, speed: Float = 3f) {
        engine.now = Reading(0.0, speed = speed, gpsOk = true, latitude = 48.1, longitude = 11.5, fps = 15f, latencyMs = 60f)
        steps.run(seconds * 20)
    }
    private fun stop() { control.stop(); steps.until("idle") { state.phase == DrivePhase.IDLE } }
    private fun on() = steps.until("off-road") { core.on && cameras.last().offRoad }
    private fun notice() = shadowOf(app.getSystemService(NotificationManager::class.java)).getNotification(Notifications.DRIVE_ID)?.extras?.getCharSequence(Notification.EXTRA_TITLE)?.toString()
    private fun shake(n: Int = 1) = repeat(n) {
        sensors.sendSensorEventToListeners(SensorEventBuilder.newBuilder().setSensor(accelerometer).setTimestamp(1_000_000_000L + it * 5_000_000L).setValues(floatArrayOf(0f, 9.8f, 0f)).build())
    }

    @Test fun `a drive without the mode does not know it`() {
        drive()
        move(2)
        shake()
        assertNull(state.offRoad)
        assertFalse(cameras.last().offRoad)
        cameras.last().onFrame(testFrame())
        assertFalse(engine.calls.any { it.startsWith("offRoad") })
        assertEquals(0, core.accels.size + recorder.pictures)
        assertFalse(desk.zeroTilt())
        assertTrue("the street around works as the phone allows", engine.street > 0)
        stop()
        assertFalse(engine.calls.any { it.startsWith("offRoad") })
        assertFalse(way.exists())
    }

    @Test fun `switched on while driving, used, and off again`() {
        drive()
        move(1)
        settings.value = Settings(offRoad = true)
        on()
        assertTrue("offRoad:/m/ground.tflite" in engine.calls)
        core.now = coreSays(side = 12f, sees = true)
        move(2)
        assertEquals(12f, state.offRoad!!.side)
        assertTrue(state.offRoad!!.sees)
        assertEquals("no GPS in this test", PlaceSource.ESTIMATED, state.offRoad!!.place)
        assertEquals("the street rests", 0, engine.street)
        assertTrue("the rest does not", engine.tier > 0)
        shake(3)
        assertEquals(3, core.accels.size)
        assertTrue(desk.zeroTilt())
        desk.record(true)
        cameras.last().onFrame(testFrame())
        move(1)
        assertEquals(1, recorder.pictures)
        assertEquals("20 per second", 20.0, recorder.rows.size.toDouble(), 2.0)
        assertEquals(RecorderMode.RUNNING, state.offRoad!!.recorder.mode)
        assertEquals("seen from outside the app too", app.getString(R.string.drive_recording), notice())
        settings.value = Settings()
        steps.until("as always") { !core.on && !cameras.last().offRoad }
        move(2)
        assertNull(state.offRoad)
        assertTrue(engine.street > 0)
        assertEquals(RecorderMode.OFF, recorder.state.mode)
        assertEquals(app.getString(R.string.drive_running), notice())
        stop()
        assertTrue("places may be kept: back on the same way tomorrow", way.exists())
        assertTrue(recorder.closed)
        assertTrue("the trip is closed as always", runBlocking { db.trips().unfinished().isEmpty() })
    }

    @Test fun `the recorder goes on in a phone that is only slow`() {
        settings.value = Settings(offRoad = true)
        drive()
        on()
        desk.record(true)
        engine.now = Reading(0.0, speed = 3f, fps = 15f, latencyMs = 900f)
        steps.run(60 * 20)
        assertEquals("all work is reduced", 0, engine.tier)
        assertEquals(RecorderMode.RUNNING, recorder.state.mode)
        stop()
    }

    @Test fun `a tone at the driver's own limit, once each time`() {
        settings.value = Settings(offRoad = true, tiltSideLimit = 20, tiltNoseLimit = 30)
        drive()
        on()
        val played = speakers.last().played
        for (lean in listOf(5f, 19f, 21f, 30f, 19f)) { core.now = coreSays(side = lean, nose = 0f); move(1) }
        assertEquals(listOf(Tone.TILT), played.map { it.tone })
        for (lean in listOf(17f, -22f)) { core.now = coreSays(side = lean, nose = 0f); move(1) }
        assertEquals("to the other side too", 2, played.size)
        core.now = coreSays(side = -22f, nose = 31f); move(1)
        assertEquals("nose up on top of it", 3, played.size)
        // A warning goes first, and the tone is not lost.
        core.now = coreSays(side = 0f, nose = 0f); move(1)
        engine.now = engine.now.copy(alert = Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 5, 1))
        steps.run(1)        // the step before may still run and would see only the lean
        core.now = coreSays(side = 25f, nose = 0f)
        steps.run(40)
        assertEquals(listOf(Tone.BRAKE, Tone.TILT), played.drop(3).map { it.tone })
        settings.value = Settings(); steps.until("off") { !core.on }
        move(1)
        assertEquals(5, played.size)
        stop()
    }

    @Test fun `no sound about lanes and limits off the road, people and vehicles as always`() {
        drive()
        move(1)
        val played = speakers.last().played
        fun say(kind: AlertKind, serial: Long) { engine.now = engine.now.copy(alert = Alert(kind, AlertLevel.CAUTION, serial, 0)); steps.run(40) }
        say(AlertKind.LANE_DRIFT, 1); say(AlertKind.SPEEDING, 2)
        assertEquals(2, played.size)
        settings.value = Settings(offRoad = true)
        on()
        say(AlertKind.LANE_DRIFT, 3); say(AlertKind.SPEEDING, 4)
        assertEquals(2, played.size)
        say(AlertKind.PERSON_AHEAD, 5); say(AlertKind.CLOSING_IN, 6)
        assertEquals(4, played.size)
        val moment = state.copy(reading = state.reading!!.copy(limit = Limit.Kmh(50, false), alert = Alert(AlertKind.SPEEDING, AlertLevel.CAUTION, 7, 0)))
        assertEquals("the phone on the dashboard is silent about it too", Limit.Unknown to Alert.None, moment.shared(settings.value).let { it.limit to it.alert })
        assertEquals(Limit.Kmh(50, false), moment.shared(Settings()).limit)
        stop()
    }

    @Test fun `camera only and off-road take turns`() {
        settings.value = Settings(cameraOnly = true)
        drive()
        move(1)
        assertTrue(state.cameraOnly)
        settings.value = Settings(offRoad = true)
        on()
        val end = engine.calls.lastIndexOf("cameraOnly:")
        assertTrue("first one ends, then the other begins", end >= 0 && end < engine.calls.indexOf("offRoad:/m/ground.tflite"))
        move(1)
        assertFalse(state.cameraOnly)
        settings.value = Settings(cameraOnly = true)
        steps.until("camera alone") { engine.calls.last() == "cameraOnly:/m/road.tflite" }
        assertTrue(engine.calls.indexOf("offRoadEnds:true") < engine.calls.lastIndexOf("cameraOnly:/m/road.tflite"))
        move(1)
        assertNull(state.offRoad)
        stop()
    }

    @Test fun `the drive ends while the mode is on`() {
        settings.value = Settings(offRoad = true, savePlaces = false)
        drive()
        on()
        move(1)
        assertTrue(way.exists())
        stop()
        assertFalse("nobody may see where he was", way.exists())
        assertEquals(listOf("stopTrip", "offRoadEnds:false", "close"), engine.calls.takeLast(3))
        assertNull(control.offRoad)
        assertNull(state.offRoad)
    }

    @Test fun `the phone is turned`() {
        settings.value = Settings(offRoad = true)
        drive()
        on()
        val before = engine.calls.count { it == "recalibrate" }
        control.recalibrate()
        assertEquals(before + 1, engine.calls.count { it == "recalibrate" })
        move(1)
        stop()
        drive()
        on()
        assertTrue("what was learned after that", core.given != null)
        stop()
    }

    @Test fun `deleting all trips deletes the way too`() {
        settings.value = Settings(offRoad = true)
        drive(); on(); move(1); stop()
        assertTrue(way.exists())
        runBlocking { trips.deleteAll() }
        assertFalse(way.exists())
        // While he drives the mode goes on with an empty one.
        drive(); on(); move(1)
        runBlocking { trips.deleteAll() }
        steps.until("a new way") { engine.calls.last() == "newWay" && way.readText() == "new " }
        assertTrue(core.on)
        stop()
    }

    @Test fun `fifty switches in one drive`() {
        drive()
        repeat(50) {
            settings.value = Settings(offRoad = it % 2 == 0, cameraOnly = it % 4 == 1)
            shake()
            cameras.last().onFrame(testFrame())
            move(1, 3f)
        }
        settings.value = Settings(offRoad = true)
        on()
        stop()
        assertFalse(core.on)
        assertTrue(way.exists() && way.readText().startsWith("way "))
    }
}
