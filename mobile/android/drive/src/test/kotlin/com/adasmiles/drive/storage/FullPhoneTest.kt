package com.adasmiles.drive.storage

import android.Manifest
import android.app.Application
import android.database.sqlite.SQLiteConstraintException
import android.database.sqlite.SQLiteFullException
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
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
import com.adasmiles.drive.Steps
import com.adasmiles.drive.camera.CameraPicture
import com.adasmiles.drive.incident.Incidents
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.drive.offroad.FakeRecorder
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.Shadows.shadowOf
import java.io.File

/** A real database that may not grow any more. What does not fit into its present pages fails as on a full phone. */
@RunWith(AndroidJUnit4::class)
class FullPhoneTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val db = MilesDatabase.open(app, null)
    private val sql get() = db.openHelper.writableDatabase
    private val steps = Steps()
    private val demos = mutableListOf<FakeDemo>()
    private val files = TripFiles(File(app.noBackupFilesDir, "trips"), "miles") { 1_000_000_000 }
    private val trips = TripStore(app, db, files, { _, _ -> null }, { _, _, _ -> true }, steps.millis)
    /** Longer than what is still free inside. */
    private val long = "My car ".repeat(3000)
    private val cars = CarStore(db.cars(), db.trips(), scope, long) { 1_780_000_000_000 }

    @Before fun permissions() =
        shadowOf(app).grantPermissions(Manifest.permission.CAMERA, Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.POST_NOTIFICATIONS)

    @After fun close() { scope.cancel(); db.close() }

    private fun full(on: Boolean) {
        val pages = if (on) sql.query("PRAGMA page_count").use { it.moveToFirst(); it.getLong(0) } else 1_000_000
        sql.query("PRAGMA max_page_count = $pages").use { it.moveToFirst() }
    }

    /** Only this fails: what small entries need may still be free. */
    private fun noRoom(what: String) = sql.execSQL("CREATE TRIGGER no_room BEFORE $what BEGIN SELECT RAISE(ABORT, 'full'); END")

    private fun control() = DriveControl(
        DriveParts(
            app, recorder = { FakeRecorder() }, engine = { FakeEngine(steps) }, demo = { FakeDemo().also { demos += it } }, camera = { _, turn, onFrame -> FakeCamera(turn, onFrame) }, speaker = { FakeSpeaker() },
            encoder = { _, _ -> error("no video chip") }, models = { ModelPaths(listOf("small"), "signs") }, measured = { null }, nanos = steps.nanos, millis = steps.millis, pause = steps.pause,
        ),
        DriveStores(trips, files, Incidents(app, db.incidents(), TripFiles(File(app.noBackupFilesDir, "incidents"), "mp4")), PhoneMemory(preferences(app, "phone", scope)), MutableStateFlow(Settings()), Notifications(app)),
        cars, scope, CameraPicture(), { true }, {},
    )

    @Test fun `the first drive begins and ends without room for a car`() {
        full(true)
        val control = control()
        control.start()
        control.serviceReady(Robolectric.buildService(DriveService::class.java).get())
        steps.until("driving") { control.state.value.phase == DrivePhase.DRIVING }
        control.stop()
        steps.until("the end") { control.state.value.phase == DrivePhase.IDLE }
        assertEquals(0, runBlocking { cars.cars.first() }.size)
    }

    @Test fun `a demo ends without room for its trip, and a drive can follow`() {
        val control = control()
        control.startDemo()
        steps.until("demo") { control.state.value.phase == DrivePhase.DEMO && demos.isNotEmpty() }
        steps.run(600)
        noRoom("INSERT ON trips")
        control.stop()
        steps.until("the end") { control.state.value.phase == DrivePhase.IDLE }
        assertNull(control.state.value.finishedTrip)
        control.start()
        assertEquals(DrivePhase.STARTING, control.state.value.phase)
    }

    @Test fun `without room the last demo stays`(): Unit = runBlocking {
        fun demo(km: Int) = TripRecord(carId = 1, startMillis = 1, endMillis = 2, zoneId = "UTC", totals = TripTotals(distanceM = km * 1e3), demo = true)
        fun points(n: Int) = List(n) { TripPoint(it * 1f, 2f, 3f, null, 50, null) }
        val first = trips.saveDemo(demo(1), points(1))
        full(true)
        assertNull(trips.saveDemo(demo(2), points(5000)))
        assertEquals(listOf(first), trips.trips.first().map { it.id })
        full(false)
        assertEquals(2e3, trips.trip(trips.saveDemo(demo(2), points(5000))!!).first()!!.totals.distanceM, 1e-6)
    }

    @Test fun `a car or a fill-up is stored as a whole or not at all`(): Unit = runBlocking {
        val golf = cars.save(CarProfile(name = "Golf", pricePerUnit = 1.7))
        full(true)
        assertThrows(SQLiteFullException::class.java) { runBlocking { cars.save(CarProfile(id = golf, name = long)) } }
        assertEquals("Golf", cars.cars.first().single().name)
        full(false)

        // The entry finds room, what follows from it does not: entered once more it would be there twice.
        val fill = FillUp(carId = golf, timeMillis = 5, amount = 40.0, pricePerUnit = 1.9, full = true, odometerKm = 1000.0)
        noRoom("UPDATE ON cars")
        assertThrows(SQLiteConstraintException::class.java) { runBlocking { cars.addFillUp(fill) } }
        assertTrue(cars.fillUps(golf).first().isEmpty())
        sql.execSQL("DROP TRIGGER no_room")
        cars.addFillUp(fill)
        assertEquals(1, cars.fillUps(golf).first().size)
        assertEquals(1.9, cars.cars.first().single().pricePerUnit, 1e-9)

        noRoom("DELETE ON cars")
        assertThrows(SQLiteConstraintException::class.java) { runBlocking { cars.delete(golf) } }
        assertEquals("the car stays with its fill-ups", 1, cars.fillUps(golf).first().size)
    }
}
