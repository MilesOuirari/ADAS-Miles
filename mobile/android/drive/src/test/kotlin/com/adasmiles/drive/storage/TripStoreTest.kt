package com.adasmiles.drive.storage

import android.content.Context
import android.net.Uri
import androidx.core.content.FileProvider
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.ExportFormat
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.trip.Logbook
import com.adasmiles.trip.facts
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config
import java.io.File

/** The provider remembers its folders in a static field, but every test has new ones. */
internal fun forgetSharedFolders() =
    FileProvider::class.java.getDeclaredField("sCache").apply { isAccessible = true }.let { (it.get(null) as MutableMap<*, *>).clear() }

@RunWith(AndroidJUnit4::class)
class TripStoreTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val db = MilesDatabase.open(context, null)
    private val files = TripFiles(File(context.noBackupFilesDir, "trips"), "miles") { 1_000_000_000 }
    private val day = 24 * 3600_000L
    private var now = 1_780_000_000_000L
    private var asked = 0
    private var answer: String? = "Hauptstr. 5, 80331 München"
    private var exportWorks = true
    private val store = TripStore(context, db, files, { _, _ -> asked++; answer }, { from, to, places ->
        if (exportWorks) File(to).writeText(if (places) File(from).readText() else "no places")
        exportWorks
    }) { now }
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    @Before fun freshProvider() = forgetSharedFolders()
    @After fun close() { scope.cancel(); db.close() }

    private fun trip(km: Double = 12.0, car: Long = 1) = TripRecord(
        carId = car, startMillis = now, endMillis = now + 1200_000, zoneId = "Europe/Berlin", totals = TripTotals(distanceM = km * 1000, energy = 0.7),
        startLat = 48.1, startLon = 11.5, endLat = 48.2, endLon = 11.6, odometerStartKm = 1000.0, odometerEndKm = 1000.0 + km,
    )
    private val points = listOf(TripPoint(1f, 2f, 3f, null, 50, null))

    private suspend fun drive(t: TripRecord = trip(), content: String = "recording", savePlaces: Boolean = true): Long {
        val file = files.create(t.startMillis).apply { writeText(content) }
        val id = store.begin(t.copy(file = file.name))
        store.save(t.copy(id = id, file = file.name), points, open = false)
        store.complete(id, savePlaces)
        now += 3600_000
        return id
    }

    private suspend fun versions(id: Long) = db.logbook().all().count { it.tripId == id }

    @Test fun `a trip appears only when it is finished`() = runBlocking {
        val id = store.begin(trip())
        assertEquals(emptyList<TripRecord>(), store.trips.first())
        assertNull(store.trip(id).first())
        store.save(trip().copy(id = id), points, open = true)
        assertEquals(0, store.trips.first().size)
        store.save(trip().copy(id = id), points, open = false)
        assertEquals(id, store.trips.first().single().id)
        assertEquals(points, store.points(id))
    }

    @Test fun `addresses are looked up after the trip and only if wanted`() = runBlocking {
        val a = drive()
        assertEquals(2, asked)
        assertEquals("Hauptstr. 5, 80331 München", store.trip(a).first()!!.startPlace)
        assertEquals("the logbook knows it too", answer, db.logbook().last()!!.toEntry().facts!!.endPlace)
        drive(savePlaces = false)
        assertEquals("nobody was asked", 2, asked)
    }

    @Test fun `an edit before the address is known does not lose the address`() = runBlocking {
        val id = store.begin(trip())
        store.save(trip().copy(id = id), points, open = false)
        store.edit(id, TripPurpose.BUSINESS, BusinessDetails(), "")
        store.complete(id, savePlaces = true)
        val last = db.logbook().last()!!.toEntry().facts!!
        assertEquals(TripPurpose.BUSINESS, last.purpose)
        assertEquals(answer, last.endPlace)
        assertEquals(2, versions(id))
    }

    @Test fun `all data deleted during a drive stay deleted`() = runBlocking {
        val id = store.begin(trip())
        store.deleteAll()
        assertFalse(store.save(trip().copy(id = id), points, open = true))
        assertFalse(store.save(trip().copy(id = id), points, open = false))
        assertEquals(emptyList<TripPoint>(), store.points(id))
        store.complete(id, savePlaces = true)
        assertEquals(0, db.logbook().all().size)
    }

    @Test fun `without network the address is added later and noted as a change`() = runBlocking {
        answer = null
        val id = drive()
        assertEquals("", store.trip(id).first()!!.startPlace)
        assertEquals(1, versions(id))
        answer = "Dorfplatz 1, 82211 Herrsching"
        store.tidy(90, savePlaces = true)
        assertEquals(answer, store.trip(id).first()!!.startPlace)
        assertEquals(2, versions(id))
        asked = 0
        store.tidy(90, savePlaces = true)
        assertEquals("asked once is enough", 0, asked)
        assertNull(Logbook.firstDamaged(db.logbook().all().map { it.toEntry() }))
    }

    @Test fun `edits add versions and never touch old ones`() = runBlocking {
        val id = drive()
        val first = db.logbook().all().single()
        val details = BusinessDetails("Augsburg", "Beratung", "Firma Beispiel", "Baustelle A8")
        store.edit(id, TripPurpose.BUSINESS, details, "Notiz")
        store.edit(id, TripPurpose.BUSINESS, details, "Notiz")
        val all = db.logbook().all()
        assertEquals("the same again is no change", 2, all.size)
        assertEquals(first, all[0])
        assertEquals(details, all[1].toEntry().facts!!.business)
        assertNull(Logbook.firstDamaged(all.map { it.toEntry() }))
        val t = store.trip(id).first()!!
        assertEquals(TripPurpose.BUSINESS to details, t.purpose to t.business)
        store.edit(999, TripPurpose.PRIVATE, details, "")
        assertEquals("unknown trip", 2, db.logbook().all().size)
    }

    @Test fun `the logbook gets a new version only if it says something new`() = runBlocking {
        answer = null
        val id = drive()
        store.edit(id, TripPurpose.PRIVATE, BusinessDetails(), "")
        assertEquals(2, versions(id))
        store.edit(id, TripPurpose.PRIVATE, BusinessDetails(), "with my family")
        answer = "Dorfplatz 1, 82211 Herrsching"
        store.tidy(90, savePlaces = true)
        assertEquals(answer, store.trip(id).first()!!.endPlace)
        assertEquals("notes and places of private trips are not written", 2, versions(id))
    }

    @Test fun `old trips keep the car they were driven with`() = runBlocking {
        val golf = db.cars().put(CarProfile(name = "Golf", plate = "M-AB 1").toRow(0))
        val id = drive(trip(car = golf))
        db.cars().put(CarProfile(id = golf, name = "Golf old", plate = "M-XY 9").toRow(0))
        store.edit(id, TripPurpose.COMMUTE, BusinessDetails(), "")
        assertEquals("M-AB 1", db.logbook().last()!!.toEntry().facts!!.plate)
        db.cars().delete(golf)
        store.edit(id, TripPurpose.BUSINESS, BusinessDetails(), "")
        assertEquals("Golf", db.logbook().last()!!.toEntry().facts!!.carName)
        assertEquals(3, versions(id))
    }

    @Test fun `deleting a trip keeps its line in the logbook`() = runBlocking {
        val id = drive(); val other = drive()
        store.delete(id)
        assertEquals(listOf(other), store.trips.first().map { it.id })
        assertEquals(emptyList<TripPoint>(), store.points(id))
        assertEquals(1, files.folder.list()!!.size)
        assertEquals(setOf(id, other), db.logbook().all().map { it.tripId }.toSet())
    }

    @Test fun `the logbook shows every line it will export, in its latest version`() = runBlocking {
        val golf = db.cars().put(CarProfile(name = "Golf", plate = "M-AB 1").toRow(0))
        val id = drive(trip(car = golf))
        val other = drive(trip(km = 7.0, car = golf))
        store.edit(id, TripPurpose.BUSINESS, BusinessDetails("Augsburg", "Beratung", "Firma Beispiel"), "")
        store.delete(id)
        db.cars().delete(golf)
        val lines = store.logbook.first()
        assertEquals(listOf(id, other), lines.map { it.trip.id })
        assertEquals(listOf("Golf" to "M-AB 1"), lines.map { it.car.name to it.car.plate }.distinct())
        val t = lines.first().trip
        assertEquals(listOf(golf, TripPurpose.BUSINESS, "Augsburg", answer, 12_000.0), listOf(t.carId, t.purpose, t.business.destination, t.endPlace, t.totals.distanceM))
        store.deleteAll()
        assertEquals(0, store.logbook.first().size)
    }

    @Test fun `delete all leaves nothing behind and the logbook stays protected`() = runBlocking {
        drive(); drive()
        store.exportLogbook(1, 0, now, ExportFormat.CSV)
        store.deleteAll()
        assertEquals(0, store.trips.first().size)
        assertEquals(0, db.logbook().all().size)
        assertEquals(0, files.folder.list()!!.size)
        assertEquals(0, SharedFiles.folder(context).list()!!.size)
        drive()
        assertEquals("a new logbook starts at 1", 1L, db.logbook().last()!!.sequence)
        assertTrue(runCatching { db.openHelper.writableDatabase.execSQL("DELETE FROM logbook") }.isFailure)
    }

    @Test fun `a trip cut off by a crash is recovered with recording and diagram`() = runBlocking {
        val file = files.create(now).apply { writeText("half") }
        val id = store.begin(trip(0.0).copy(file = file.name))
        store.save(trip(4.2).copy(id = id, file = file.name), points, open = true)
        // Next start of the app: a new store on the same data.
        val next = TripStore(context, db, files, { _, _ -> answer }, { _, _, _ -> true }) { now }
        next.tidy(90, savePlaces = true)
        val t = next.trips.first().single()
        assertEquals(4200.0, t.totals.distanceM, 0.0)
        assertEquals(file.path, t.file)
        assertEquals(points, next.points(id))
        assertEquals(answer, t.endPlace)
        assertEquals(1, versions(id))
    }

    @Test fun `tidying does not touch the trip being driven`() = runBlocking {
        val file = files.create(now).apply { writeText("x") }
        val id = store.begin(trip(0.0).copy(file = file.name))
        store.tidy(90, savePlaces = true)
        assertTrue(file.exists())
        assertTrue(db.trips().get(id)!!.open)
    }

    @Test fun `a crash before the car moved leaves no trip`() = runBlocking {
        val id = store.begin(trip(0.0))
        TripStore(context, db, files, { _, _ -> null }, { _, _, _ -> true }) { now }.tidy(90, true)
        assertNull(db.trips().get(id))
        assertEquals(0, db.logbook().all().size)
    }

    @Test fun `recordings are deleted after the chosen time, trips stay`() = runBlocking {
        val old = drive()
        now += 20 * day
        val young = drive()
        files.create(5).writeText("belongs to nobody")
        now += 80 * day
        store.tidy(90, savePlaces = false)
        assertNull(store.trip(old).first()!!.file)
        assertNotNull(store.trip(young).first()!!.file)
        assertEquals(1, files.folder.list()!!.size)
        now += 1000 * day
        store.tidy(0, savePlaces = false)
        assertNotNull("0 = keep", store.trip(young).first()!!.file)
    }

    @Test fun `without places the recording loses them too`() = runBlocking {
        val file = files.create(7).apply { writeText("48.1 11.5") }
        store.forgetPlaces(file.name)
        assertEquals("no places", file.readText())
        assertEquals("no leftovers", 1, files.folder.list()!!.size)
        exportWorks = false
        file.writeText("48.1 11.5")
        store.forgetPlaces(file.name)
        assertFalse("rather no recording than one with places", file.exists())
    }

    @Test fun `only the latest demo is kept and never in the logbook`() = runBlocking {
        drive()
        store.saveDemo(trip().copy(demo = true), points)
        val second = store.saveDemo(trip().copy(demo = true), points)!!
        store.complete(second, true)
        store.edit(second, TripPurpose.BUSINESS, BusinessDetails(), "x")
        store.tidy(90, true)
        assertEquals(listOf(true, false), store.trips.first().sortedBy { !it.demo }.map { it.demo })
        assertEquals(1, db.logbook().all().size)
    }

    private fun read(address: String?): ByteArray = context.contentResolver.openInputStream(Uri.parse(address!!))!!.use { it.readBytes() }

    @Test fun `replay is shared with or without places`() = runBlocking {
        val id = drive(content = "48.1 11.5")
        assertEquals("48.1 11.5", String(read(store.shareReplay(id, keepPlaces = true))))
        val without = store.shareReplay(id, keepPlaces = false)
        assertEquals("no places", String(read(without)))
        assertTrue(without, without!!.startsWith("content://"))
        exportWorks = false
        assertNull(store.shareReplay(id, false))
        assertNull(store.shareReplay(4711, false))
    }

    // The PDF itself needs the real system: only its pages are drawn in LogbookPdfTest.
    @Test fun `logbook as table`() = runBlocking {
        CarStore(db.cars(), db.trips(), scope, "My car").save(CarProfile(name = "Golf", plate = "M-AB 123"))
        val id = drive()
        store.edit(id, TripPurpose.BUSINESS, BusinessDetails("Augsburg", "Beratung", "Firma Beispiel"), "")
        val other = drive(trip(car = 2))
        val csv = String(read(store.exportLogbook(1, 0, now, ExportFormat.CSV)))
        assertTrue(csv, "Firma Beispiel" in csv)
        assertEquals("one line per trip and a heading, other cars left out", 2, csv.trim().lines().size)
        assertTrue(other > id)
        assertEquals("nothing in this period", 1, String(read(store.exportLogbook(1, 0, 1, ExportFormat.CSV))).trim().lines().size)
    }

    @Config(qualifiers = "de")
    @Test fun `file names follow the language`() = runBlocking {
        drive()
        assertTrue("Fahrtenbuch_" in store.exportLogbook(1, 0, now, ExportFormat.CSV)!!)
    }

    @Test fun `how long the car stood`() = runBlocking {
        assertNull(store.restHours(1, now))
        drive()
        assertEquals((3600_000 - 1200_000) / 3600_000.0, store.restHours(1, now)!!, 1e-9)
        assertNull("another car", store.restHours(2, now))
    }

    // Cars

    private fun cars() = CarStore(db.cars(), db.trips(), scope, "My car") { now }

    @Test fun `the first drive creates a car, later ones use it`() = runBlocking {
        val cars = cars()
        val a = cars.forTrip()
        assertEquals("My car", a.name)
        cars.active.first { it.id == a.id }
        assertEquals(a.id, cars.forTrip().id)
        assertEquals(1, cars.cars.first().size)
    }

    @Test fun `right after the start of the app the car of the driver is known already`() = runBlocking {
        val golf = cars().save(CarProfile(name = "Golf", plate = "M-AB 1"))
        // A scope that never runs anything: the database has not answered yet.
        val early = CarStore(db.cars(), db.trips(), CoroutineScope(Job().apply { cancel() }), "My car") { now }
        assertEquals(0L, early.active.value.id)
        assertEquals("for the report of an accident", "M-AB 1", early.chosen().plate)
        assertEquals(golf, early.forTrip().id)
        assertEquals("no second car", 1, early.cars.first().size)
    }

    @Test fun `a deleted car is gone for the driver but still known to its trips`() = runBlocking {
        val cars = cars()
        val zoe = cars.save(CarProfile(name = "Zoe", energy = Energy.ELECTRIC))
        val golf = cars.save(CarProfile(name = "Golf"))
        val unused = cars.save(CarProfile(name = "Unused"))
        cars.choose(zoe)
        drive(trip(car = zoe))
        cars.delete(zoe)
        cars.delete(unused)
        assertEquals(listOf("Golf"), cars.cars.first().map { it.name })
        cars.active.first { it.id == golf }
        assertEquals(golf, cars.forTrip().id)
        assertEquals(listOf(Energy.ELECTRIC), cars.removed.first().map { it.energy })
        store.deleteAll()
        assertEquals("nobody needs it any more", 0, cars.removed.first().size)
    }

    @Test fun `without a car of his own the driver starts again with the unknown one`() = runBlocking {
        val cars = cars()
        val a = cars.save(CarProfile(name = "A"))
        drive(trip(car = a))
        cars.active.first { it.id == a }
        cars.delete(a)
        cars.active.first { it.id == 0L }
        assertEquals("My car", cars.forTrip().name)
    }

    @Test fun `choosing works even if the clock was set back`() = runBlocking {
        val cars = cars()
        val a = cars.save(CarProfile(name = "A")); val b = cars.save(CarProfile(name = "B"))
        cars.choose(b)
        assertEquals("B", cars.active.first { it.id == b }.name)
        now -= 400 * day
        cars.choose(a)
        cars.active.first { it.id == a }
        cars.save(CarProfile(id = a, name = "A2"))
        assertEquals("editing keeps the choice", "A2", cars.active.first { it.name == "A2" }.name)
        cars.delete(a)
        assertEquals("B", cars.active.first { it.id == b }.name)
    }

    @Test fun `fill-ups set price and odometer and teach the model`() = runBlocking {
        val cars = cars()
        val id = cars.save(CarProfile(name = "A", odometerKm = 900.0))
        cars.addFillUp(FillUp(carId = id, timeMillis = now, amount = 40.0, pricePerUnit = 1.88, full = true, odometerKm = 1000.0))
        var car = cars.cars.first().single()
        assertEquals(1.88 to 1000.0, car.pricePerUnit to car.odometerKm)
        // 600 km with 48 l where the model expects 0.7 l per 12 km = 35 l.
        repeat(50) { now += 3600_000; drive(trip(car = id)) }
        now += 3600_000
        cars.addFillUp(FillUp(carId = id, timeMillis = now, amount = 48.0, pricePerUnit = 1.79, full = true, odometerKm = 1600.0))
        car = cars.cars.first().single()
        assertTrue("learned ${car.learnedFactor}", car.learnedFactor in 1.02..1.6)
        cars.addFillUp(FillUp(carId = id, timeMillis = now - 200 * day, amount = 30.0, pricePerUnit = 1.2, full = true, odometerKm = 10.0))
        car = cars.cars.first().single()
        assertEquals("an old one entered later changes neither", 1.79 to 1600.0, car.pricePerUnit to car.odometerKm)
        assertEquals(3, cars.fillUps(id).first().size)
    }

    @Test fun `the odometer goes on with every trip`() = runBlocking {
        val cars = cars()
        val id = cars.save(CarProfile(name = "A", odometerKm = 1000.0))
        drive(trip(car = id))
        assertEquals(1012.0, cars.cars.first().single().odometerKm!!, 1e-9)
        assertFalse(cars.forTrip().odometerKm == 1000.0)
    }
}
