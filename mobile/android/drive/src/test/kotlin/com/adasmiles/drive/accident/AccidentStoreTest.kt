package com.adasmiles.drive.accident

import android.content.Context
import android.net.Uri
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.coordinates
import com.adasmiles.drive.storage.SharedFiles
import com.adasmiles.drive.storage.forgetSharedFolders
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.GraphicsMode
import java.io.File
import java.util.TimeZone
import java.util.concurrent.ConcurrentLinkedQueue

@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class AccidentStoreTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val folder = File(context.noBackupFilesDir, "accidents")
    private var now = 1_797_000_000_000L
    private var position: suspend () -> Position? = { null }
    private var address: suspend () -> String? = { null }
    private var asked = 0
    private var savePlaces = true
    /** Whatever goes wrong in the background. */
    private val crashes = ConcurrentLinkedQueue<Throwable>()
    private fun newScope() = CoroutineScope(SupervisorJob() + Dispatchers.Default + CoroutineExceptionHandler { _, e -> crashes += e })
    private var scope = newScope()
    private var store = open()

    private fun open() = AccidentStore(
        context, folder, scope, { CarProfile(id = 3, name = "VW Golf", plate = "M-AB 1234") }, { position() },
        { _, _ -> asked++; address() }, { savePlaces },
    ) { now }

    /** The process ends and the app starts again. */
    private fun restart(between: () -> Unit = {}) { scope.cancel(); between(); scope = newScope(); store = open() }

    @Before fun freshProvider() = forgetSharedFolders()
    @After fun close() = scope.cancel()

    /** A store that waits for something that never comes must fail, not hang. */
    private fun test(steps: suspend CoroutineScope.() -> Unit) {
        runBlocking { withTimeout(20_000, steps) }
        assertEquals("no job failed", emptyList<Throwable>(), crashes.toList())
    }
    private suspend fun report(id: Long) = store.report(id).first()!!
    private suspend fun until(what: String, condition: suspend () -> Boolean) = try { withTimeout(8_000) { while (!condition()) delay(10) } } catch (_: TimeoutCancellationException) { throw AssertionError("never: $what") }
    private fun text(id: Long) = File(folder, "$id/report.json")
    private suspend fun saved(id: Long, words: String) = until("$words on the disk") { text(id).isFile && words in text(id).readText() }

    private val full = AccidentReport(
        0, 0, "", 47.7, 10.3, "Hauptstr. 5, 87435 Kempten", "Eva Muster", "Golf", "KE-A 1", "Beispiel Versicherung",
        listOf(OtherParty("a", "b", "c", "d", "e", "f", "g"), OtherParty("Zweiter")), "Zeuge", "Wache Mitte", "77/26", false, "Zeile 1\nZeile \"2\" 🚗", "Delle",
        emptyList(), setOf(AccidentStep.SAFE, AccidentStep.STORY),
    )

    @Test fun `a new report knows time and car and is there at once`() = test {
        position = { delay(60_000); null }
        val home = TimeZone.getDefault()
        TimeZone.setDefault(TimeZone.getTimeZone("Europe/Lisbon"))
        val r = try { report(store.begin()) } finally { TimeZone.setDefault(home) }
        assertEquals("the clocks at the place", "Europe/Lisbon", r.zoneId)
        assertEquals(now, r.timeMillis)
        assertEquals("VW Golf" to "M-AB 1234", r.ownCar to r.ownPlate)
        assertTrue("still looking for the place", r.id in store.locating.value)
        assertNotEquals("the clock may stand still or go back", r.id, store.begin())
    }

    @Test fun `everything typed survives the end of the process`() = test {
        val id = store.begin()
        val typed = full.copy(id = id, timeMillis = now, zoneId = report(id).zoneId)
        store.update(id) { typed }
        assertEquals("at once", typed, report(id))
        saved(id, "Zeile 1")
        restart()
        assertEquals(typed, report(id))
        store.update(id) { it.copy(injured = null, other = emptyList(), done = emptySet()) }
        until("the change on the disk") { "Zweiter" !in text(id).readText() }
        restart()
        assertEquals(typed.copy(injured = null, other = emptyList(), done = emptySet()), report(id))
    }

    @Test fun `quick typing is written while it goes on and ends complete`() = test {
        val id = store.begin()
        val word = "Der Lkw kam von rechts und bremste nicht"
        for (n in 1..word.length) { store.update(id) { it.copy(whatHappened = word.take(n)) }; delay(20) }
        assertTrue("not only at the end", text(id).isFile && "Der Lkw" in text(id).readText())
        saved(id, word)
    }

    @Test fun `changes from several sides are all kept`() = test {
        val id = store.begin()
        (1..200).map { n -> async(Dispatchers.Default) { store.update(id) { it.copy(witnesses = it.witnesses + "$n;") } } }.awaitAll()
        assertEquals((1..200).toSet(), report(id).witnesses.trimEnd(';').split(';').map { it.toInt() }.toSet())
    }

    @Test fun `position and address arrive later and never replace what was typed`() = test {
        val gps = CompletableDeferred<Position?>()
        val street = CompletableDeferred<String?>()
        position = { gps.await() }
        address = { street.await() }
        val id = store.begin()
        val other = store.begin()
        assertNull(report(id).coordinates)
        gps.complete(Position(47.723451, -10.312345))
        until("position") { report(id).coordinates == "N 47.72345°, W 10.31235°" }
        store.update(id) { it.copy(place = "Am Brunnen") }
        street.complete("Hauptstr. 5, 87435 Kempten")
        until("end of the search") { store.locating.value.isEmpty() }
        assertEquals("Am Brunnen", report(id).place)
        assertEquals("Hauptstr. 5, 87435 Kempten", report(other).place)
    }

    @Test fun `nobody is asked for an address if the driver does not want it`() = test {
        position = { Position(47.7, 10.3) }
        savePlaces = false
        val id = store.begin()
        until("position") { report(id).lat != null && store.locating.value.isEmpty() }
        assertEquals(0, asked)
        assertEquals("", report(id).place)
    }

    @Test fun `what is missing can be looked for again, what is there stays`() = test {
        val id = store.begin()
        until("no position") { store.locating.value.isEmpty() }
        assertNull(report(id).coordinates)
        position = { Position(1.0, 2.0) }
        store.locate(id)
        until("position") { report(id).lat == 1.0 && store.locating.value.isEmpty() }
        assertEquals("no network", "", report(id).place)
        address = { "Dorfplatz 1" }
        position = { Position(3.0, 4.0) }
        store.locate(id)
        until("address") { report(id).place == "Dorfplatz 1" }
        assertEquals("the first position is that of the accident", 1.0, report(id).lat!!, 0.0)
    }

    @Test fun `a deleted report does not come back`() = test {
        val gps = CompletableDeferred<Position?>()
        position = { gps.await() }
        val id = store.begin()
        val kept = store.begin()
        saved(id, "Golf")
        val photo = store.newPhoto(id)!!
        store.update(id) { it.copy(place = "x") }
        store.delete(id)
        assertFalse(File(folder, "$id").exists())
        store.update(id) { it.copy(place = "y") }
        gps.complete(Position(1.0, 2.0))
        put(photo, picture())
        assertFalse(store.addPhoto(id, true))
        store.update(kept) { it.copy(place = "later") }
        saved(kept, "later")
        assertFalse(File(folder, "$id").exists())
        assertNull(store.report(id).first())
        assertEquals(listOf(kept), store.reports.first().map { it.id })
        assertNull(store.newPhoto(id))
        assertNull(store.export(id))
    }

    @Test fun `the sheet made for others and a photo on its way are deleted with the report`() = test {
        val id = store.begin()
        now += 60_000
        val kept = store.begin()
        // Without a phone nothing is drawn into it, but the file is there.
        for (r in listOf(id, kept)) store.export(r)
        put(store.newPhoto(id)!!, picture())
        fun copies() = SharedFiles.folder(context).walk().filter { it.isFile }.map { it.name.substringAfterLast('.') }.toList()
        assertEquals(listOf("jpg", "pdf", "pdf"), copies().sorted())
        store.delete(id)
        assertEquals("the other report was not meant", listOf("pdf"), copies())
    }

    // Photos

    private fun picture() = File(context.cacheDir, "source.jpg").also { TestPhoto.write(it, 40, 30) }.readBytes()
    /** What the camera app does with the address. */
    private fun put(address: String, bytes: ByteArray) = context.contentResolver.openOutputStream(Uri.parse(address), "w")!!.use { it.write(bytes) }
    private fun waiting() = SharedFiles.folder(context).list().orEmpty().toList()

    @Test fun `a photo moves into the report unchanged, also after the process ended`() = test {
        val id = store.begin()
        val a = store.newPhoto(id)!!
        assertTrue(a, a.startsWith("content://"))
        put(a, picture())
        saved(id, "Golf")
        restart()
        assertTrue(store.addPhoto(id, true))
        assertEquals(listOf("1.jpg"), report(id).photos)
        assertArrayEquals(picture(), File(store.photoPath(id, "1.jpg")).readBytes())
        assertEquals("nothing is left for other apps", emptyList<String>(), waiting())
        assertFalse("the same again", store.addPhoto(id, true))
        val b = store.newPhoto(id)!!
        put(b, picture())
        assertTrue(store.addPhoto(id, true))
        store.deletePhoto(id, "1.jpg")
        assertEquals(listOf("2.jpg"), report(id).photos)
        assertFalse(File(store.photoPath(id, "1.jpg")).exists())
        saved(id, "2.jpg")
        restart()
        assertEquals(listOf("2.jpg"), report(id).photos)
    }

    @Test fun `a photo that comes back while the reports are still being read waits for them`() = test {
        val id = store.begin()
        put(store.newPhoto(id)!!, picture())
        saved(id, "Golf")
        // A hundred reports take a while to read, so the photo is always first.
        for (n in 1..100) put(n.toLong(), """{"place":"$n"}""")
        restart()
        assertTrue(store.addPhoto(id, true))
        assertEquals(listOf("1.jpg"), report(id).photos)
    }

    @Test fun `no photo when it was cancelled, empty or no picture`() = test {
        val id = store.begin()
        fun camera(bytes: ByteArray?) = runBlocking { store.newPhoto(id)!!.also { a -> bytes?.let { put(a, it) } } }
        camera(null)
        assertFalse("the camera wrote nothing", store.addPhoto(id, true))
        camera(ByteArray(0))
        assertFalse("empty file", store.addPhoto(id, true))
        camera("no picture".toByteArray())
        assertFalse("not a picture", store.addPhoto(id, true))
        camera(picture())
        assertFalse("cancelled, although there is a file", store.addPhoto(id, false))
        camera(picture())
        camera(null)
        assertFalse("left over from the time before", store.addPhoto(id, true))
        assertEquals(emptyList<String>(), report(id).photos)
        assertEquals(emptyList<String>(), waiting())
    }

    @Test fun `photos are found again although their names were never noted`() = test {
        val id = store.begin()
        saved(id, "Golf")
        restart {
            for (n in listOf(10, 2)) TestPhoto.write(File(folder, "$id/$n.jpg"), 8, 8)
            File(folder, "$id/3.jpg").createNewFile()
        }
        assertEquals("in the order of taking, without the empty one", listOf("2.jpg", "10.jpg"), report(id).photos)
        val a = store.newPhoto(id)!!
        put(a, picture())
        store.addPhoto(id, true)
        assertEquals("no number twice", "11.jpg", report(id).photos.last())
    }

    // Files of other versions and damaged ones

    private fun put(id: Long, json: String) = File(folder, "$id").mkdirs().also { text(id).writeText(json) }

    @Test fun `files of older and newer versions are read`() = test {
        put(5, """{"timeMillis":5,"place":"Kempten","done":["SAFE","DANCE"],"weather":{"rain":true},"photos":["9.jpg"],"injured":true,"other":[{"name":"A","shoeSize":44}]}""")
        put(6, "{}")
        restart()
        val r = report(5)
        assertEquals(listOf("Kempten", true, setOf(AccidentStep.SAFE), listOf(OtherParty("A"))), listOf(r.place, r.injured, r.done, r.other))
        assertEquals("a photo that is gone is not promised", emptyList<String>(), r.photos)
        assertEquals("", report(6).place)
        assertEquals("newest first", listOf(5L, 6L), store.reports.first().map { it.id })
    }

    @Test fun `a damaged text does not hide the photos or other reports`() = test {
        put(5, """{"timeMillis":5,"pla""")
        TestPhoto.write(File(folder, "5/1.jpg"), 8, 8)
        put(6, "")
        put(7, """{"place":"Kempten"}""")
        File(folder, "notes.txt").writeText("not ours")
        restart()
        assertEquals(setOf(5L, 7L), store.reports.first().map { it.id }.toSet())
        assertEquals(listOf("1.jpg"), report(5).photos)
    }

    @Test fun `says when it cannot save and tries again`() = test {
        folder.deleteRecursively()
        // Nothing can be written below a file.
        folder.writeText("full")
        val id = store.begin()
        store.update(id) { it.copy(place = "Kempten") }
        until("warning") { store.unsaved.value }
        assertEquals("still in memory", "Kempten", report(id).place)
        // Longer than the typing needs to settle: from now on only the second try can save it.
        delay(1_000)
        folder.delete()
        until("saved again") { !store.unsaved.value }
        assertTrue("Kempten" in text(id).readText())
    }
}
