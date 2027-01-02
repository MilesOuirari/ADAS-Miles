package com.adasmiles.drive.offroad

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.OffRoadPacket
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.WayPicture
import com.adasmiles.drive.PhoneMemory
import com.adasmiles.drive.camera.testFrame
import com.adasmiles.drive.sensors.Fix
import com.adasmiles.drive.sensors.MountTurn
import com.adasmiles.drive.storage.preferences
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.atomic.AtomicBoolean

@RunWith(AndroidJUnit4::class)
class OffRoadSessionTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val memory = PhoneMemory(preferences(app, "phone${System.nanoTime()}", scope))
    private val calls = CopyOnWriteArrayList<String>()
    private val core = FakeOffRoad(calls)
    private val recorder = FakeRecorder()
    private val folder = File(app.noBackupFilesDir, "way${System.nanoTime()}")
    private val file = File(folder, "way.bin")
    private var millis = System.currentTimeMillis()
    private val feeds = CopyOnWriteArrayList<Boolean>()

    private fun session(car: Long = 1, turn: Int = 90, goesOn: Boolean = false) = OffRoadSession(
        OffRoadParts(core, recorder, WayFile(folder) { millis }, memory, { RecordingInfo("1.0", "phone", turn) }, { 7_000_000_000 }, { millis }), car, MountTurn(turn), scope, goesOn,
    ) { feeds += it }

    @After fun close() { scope.cancel(); folder.deleteRecursively() }

    private fun OffRoadSession.use(on: Boolean, keep: Boolean = true) = runBlocking { use(on, "/m/ground.tflite", keep) }
    private fun OffRoadSession.close(keep: Boolean = true) = runBlocking { close(keep) }
    private fun until(what: String, condition: () -> Boolean) {
        val end = System.nanoTime() + 10_000_000_000
        while (!condition()) { if (System.nanoTime() > end) throw AssertionError("never happened: $what"); Thread.sleep(2) }
    }
    private val fix = Fix(7_000_000_000, 48.0, 11.0, 500f, 3f, 1f, 4f, 0.2f)

    @Test fun `off means that nothing happens`() {
        val s = session()
        s.use(false)
        s.tick(); s.second(1.0, false); s.turned(); s.goBack(true); s.newWay(); s.record(true); s.gps(fix); s.picture(testFrame())
        assertFalse(s.zeroTilt())
        assertNull(s.way()); assertNull(s.ground()); assertNull(s.moment(1.0, null, fix, null))
        s.close()
        assertEquals(emptyList<String>(), calls.toList())
        assertEquals(emptyList<Boolean>(), feeds.toList())
        assertEquals(0, recorder.pictures + recorder.fixes)
        assertNull(recorder.about)
        assertFalse("not even a folder", folder.exists())
    }

    @Test fun `turned while the mode is off`() {
        session().run { use(true); close() }
        assertNotNull(runBlocking { memory.offRoad(1, 90) })
        val s = session()
        s.turned()
        until("forgotten") { runBlocking { memory.offRoad(1, 90) } == null }
        s.use(true)
        assertNull("the next start must not get the old zero", core.given)
        s.close()
    }

    @Test fun `turned while the core is loading`() {
        session().run { use(true); close() }
        val s = session()
        core.loading = { core.loading = {}; core.learned = FloatArray(OffRoadPacket.KEPT) { 3f }; s.turned() }
        s.use(true)
        assertNull("it gets what fits after all", core.given)
        assertTrue(core.on)
        assertNull("nor is the old one written back", runBlocking { memory.offRoad(1, 90) })
        s.close()
        assertEquals(3f, runBlocking { memory.offRoad(1, 90) }!![0])
    }

    @Test fun `on, off and on again is one way`() {
        val s = session()
        s.use(true)
        s.use(true)
        assertEquals(listOf("offRoad:/m/ground.tflite"), calls.toList())
        s.use(false)
        millis += 3 * 24 * 3600_000L
        s.use(true)
        assertEquals("way way ", file.readText())
        assertEquals(listOf(true, false, true), feeds.toList())
        assertEquals("wherever the car is now", true, core.sameDrive)
        s.close()
        assertEquals("offRoadEnds:true", calls.last())
        assertTrue(recorder.closed)
        assertFalse("three days old: it is taken away, but only now", file.exists())
    }

    @Test fun `an old way goes on only for a day`() {
        session().run { use(true); close() }
        millis = file.lastModified() + 20 * 3600_000L
        session().run { use(true); close() }
        assertEquals("way way ", file.readText())
        millis = file.lastModified() + 25 * 3600_000L
        session().run { use(true); assertEquals("way ", file.readText()); close() }
    }

    /** As the core writes it: way_file.cpp. */
    private fun head(began: Long) = ByteBuffer.allocate(40).order(ByteOrder.LITTLE_ENDIAN).put("MILESWAY".toByteArray()).putShort(1).putShort(40).putLong(began).array()

    @Test fun `the day begins with the way and not with the last drive`() {
        folder.mkdirs()
        val began = System.currentTimeMillis() - 30 * 3600_000L
        file.writeBytes(head(began))                       // written to right now
        millis = began + 23 * 3600_000L
        session().run { use(true); assertEquals(false, core.sameDrive); close() }
        assertEquals("goes on", 44L, file.length())
        millis = began + 25 * 3600_000L
        session(goesOn = true).run { use(true); assertEquals("in the middle of a drive nothing is taken away", 48L, file.length()); assertEquals(true, core.sameDrive); close() }
        assertFalse("but at its end", file.exists())
        file.writeBytes(head(began))
        session().run { use(true); assertEquals("way ", file.readText()); close() }
        file.writeBytes(head(began))
        session().close()
        assertFalse("also by a drive without the mode", file.exists())
        file.writeBytes(ByteArray(5))
        millis = System.currentTimeMillis()
        WayFile(folder) { millis }.tidy(keepPlaces = true)
        assertTrue("no head: as old as the file", file.exists())
    }

    @Test fun `without the wish to keep places nothing stays after the drive`() {
        session().run { use(true, keep = false); assertTrue(file.exists()); close(keep = false) }
        assertEquals("offRoadEnds:false", calls.last())
        assertFalse(file.exists())
        session().run { use(true); use(false); close(keep = false) }
        assertFalse("also if the mode was switched off before", file.exists())
        // The app went down in the middle of the drive and came back, long after the last point of the way was written.
        session().use(true, keep = false)
        millis = file.lastModified() + 40 * 60_000
        session(goesOn = true).use(true, keep = false)
        assertEquals("way way ", file.readText())
        millis = file.lastModified() + 60_000
        session().use(true, keep = false)
        assertEquals("another drive", "way ", file.readText())
    }

    @Test fun `a drive that is cut off and never comes back`() = runBlocking {
        var cutOff = true
        var driving = false
        var keep = false
        var waited = 0L
        val wishes = MutableSharedFlow<Boolean>(replay = 1).apply { tryEmit(false) }
        val end = CompletableDeferred<Unit>()
        val tidy = WayTidy(WayFile(folder) { millis }, { keep }, { driving }, { cutOff }) { waited = it; end.await() }
        folder.mkdirs(); file.writeText("way ")
        val job = launch(Dispatchers.Default) { tidy.watch(wishes) }
        until("it waits") { waited > 0 }
        assertTrue("longer than a drive can come back", waited > 3 * 60_000)
        tidy.now()
        assertTrue("it may still come back", file.exists())
        cutOff = false
        end.complete(Unit)
        until("gone") { !file.exists() }
        // It came back: then the drive does it at its end.
        file.writeText("way "); driving = true
        tidy.now()
        assertTrue(file.exists())
        driving = false
        tidy.now()
        assertFalse("the app comes to the screen", file.exists())
        keep = true; file.writeText("way ")
        tidy.now()
        assertTrue(file.exists())
        keep = false
        wishes.emit(true); wishes.emit(false)
        until("the driver changed his mind") { !file.exists() }
        job.cancel()
    }

    @Test fun `nothing is tidied away from under a drive`() {
        val way = WayFile(folder) { millis }
        File(way.open(keepPlaces = false, sameDrive = false)).writeText("way ")
        way.tidy(keepPlaces = false)
        assertTrue(file.exists())
        way.close(keepPlaces = false)
        assertFalse(file.exists())
    }

    @Test fun `tidying up between drives`() {
        val w = WayFile(folder) { millis }
        w.tidy(keepPlaces = true); w.tidy(keepPlaces = false)
        session().run { use(true); close() }
        w.tidy(keepPlaces = true)
        assertTrue(file.exists())
        w.tidy(keepPlaces = false)
        assertFalse(file.exists())
        session().run { use(true); close() }
        millis += 25 * 3600_000L
        w.tidy(keepPlaces = true)
        assertFalse(file.exists())
    }

    @Test fun `what was learned is for the same car and position`() {
        session().run { use(true); assertNull(core.given); close() }
        session().run { use(true); close() }
        assertArrayEquals(core.learned, core.given, 0f)
        session(car = 2).run { use(true); assertNull("another car", core.given); close() }
        session(turn = 0).run { use(true); assertNull("another position", core.given); close() }
        core.learned = FloatArray(OffRoadPacket.KEPT) { 9f }
        session().run { use(true); assertTrue(zeroTilt()); until("stored at once") { runBlocking { memory.offRoad(1, 90)?.get(3) } == 9f } }
    }

    @Test fun `zero is forgotten with the phone in another position`() {
        val s = session()
        s.use(true)
        assertTrue(s.zeroTilt())
        until("stored") { runBlocking { memory.offRoad(1, 90) } != null }
        s.turned()
        until("forgotten") { runBlocking { memory.offRoad(1, 90) } == null }
        core.level = false
        assertFalse("the car moves", s.zeroTilt())
    }

    @Test fun `the zero of an earlier drive is a question`() {
        core.now = coreSays(zeroed = true)
        fun OffRoadSession.old() = moment(1.0, null, null, null)!!.zeroOld
        session().run { use(true); assertFalse("set in this drive", old()); close() }
        session().run {
            use(true)
            assertTrue(old())
            use(false); use(true)
            assertTrue("still nobody has looked", old())
            zeroFits()
            assertFalse(old())
            use(false); use(true)
            assertFalse("once per drive is enough", old())
            close()
        }
        session().run { use(true); assertTrue(old()); assertTrue(zeroTilt()); assertFalse("set again", old()); close() }
        session(goesOn = true).run { use(true); assertFalse("the phone was not touched while the app was down", old()); close() }
    }

    @Test fun `what was learned is stored every minute`() {
        val s = session()
        s.use(true)
        for (t in 100..150) s.second(t.toDouble(), false)
        Thread.sleep(50)
        assertNull(runBlocking { memory.offRoad(1, 90) })
        s.second(160.0, false)
        until("stored") { runBlocking { memory.offRoad(1, 90) } != null }
    }

    @Test fun `the recorder gets everything, and only while it wants`() {
        val s = session()
        s.use(true)
        s.tick()
        assertEquals("nobody records", 0, recorder.rows.size)
        s.record(true)
        assertEquals("phone", recorder.about!!.phone); assertEquals(90, recorder.about!!.rotation)
        s.accel(1, 1f, 2f, 3f); s.gyro(2, 1f, 2f, 3f); s.pressure(3, 900f); s.gps(fix); s.picture(testFrame()); s.tick()
        assertEquals(listOf(1, 1, 1, 1, 1, 1), listOf(recorder.accels.size, recorder.gyros.size, recorder.pressures.size, recorder.fixes, recorder.pictures, recorder.rows.size))
        assertEquals(listOf(1L), core.accels.toList()); assertEquals(listOf(2L), core.gyros.toList())
        assertEquals(RecorderMode.RUNNING, s.moment(1.0, null, null, null)!!.recorder.mode)
        s.second(1.0, hot = true)
        assertEquals(RecorderMode.PAUSED_HOT, s.moment(1.0, null, null, null)!!.recorder.mode)
        s.tick()
        assertEquals("no line while it rests", 1, recorder.rows.size)
        s.second(2.0, hot = false)
        s.use(false)
        assertEquals("the recording ends with the mode", RecorderMode.OFF, recorder.state.mode)
    }

    @Test fun `back, and a new way`() {
        val s = session()
        s.use(true)
        core.line = WayPicture(3, null, 0f, 0f, 0f, FloatArray(0), FloatArray(0), FloatArray(0), BooleanArray(0), BooleanArray(0))
        assertEquals(3, s.way()!!.version)
        s.goBack(true)
        until("going back") { s.moment(1.0, null, null, null)?.way?.goingBack == true }
        s.newWay()
        until("begun again") { !s.moment(1.0, null, null, null)!!.way.goingBack }
        assertEquals("new ", file.readText())
        assertEquals("the mode itself goes on", listOf("offRoad:/m/ground.tflite", "goBack:true", "newWay"), calls.toList())
        s.close()
    }

    @Test fun `going back outlives a switch of the mode and a crash`() {
        fun OffRoadSession.back() = moment(1.0, null, null, null)!!.way.goingBack
        core.now = coreSays()
        val s = session()
        s.use(true)
        s.goBack(true)
        until("going back") { s.back() }
        s.use(false); s.use(true)
        assertTrue("nobody took it back", s.back())
        core.stop(keepWay = true)                          // the process dies
        session(goesOn = true).run { use(true); assertTrue(back()); goBack(false); until("taken back") { !back() }; close() }
        session().run { use(true); assertFalse(back()); close() }
    }

    @Test fun `a core that refuses is no lie on the screen`() {
        core.opens = false
        val s = session()
        s.use(true)
        assertEquals(emptyList<Boolean>(), feeds.toList())
        val o = s.moment(7.0, null, fix, null)!!
        assertNull(o.side); assertFalse(o.canZero)
        assertNotNull("GPS alone still helps", o.placeSigma)
        s.close()
    }

    @Test fun `the screen without a drive`() = runBlocking {
        val store = FakeRecordings()
        val desk = OffRoadDesk(store, WayFile(folder) { millis }) { null }
        session().run { use(true); close() }
        desk.goBack(true); desk.record(true); desk.zeroFits()
        assertTrue(file.exists())
        desk.newWay()
        assertFalse("the old one is forgotten at once", file.exists())
        assertFalse(desk.zeroTilt()); assertNull(desk.way()); assertNull(desk.ground())
        assertEquals("content://a", desk.shareRecording("a")); assertNull(desk.shareRecording("x"))
        desk.deleteRecording("a")
        assertEquals(listOf("b"), store.all.value.map { it.id })
        desk.deleteAllRecordings()
        assertEquals(0, store.all.value.size)
    }

    @Test fun `switching while everything runs`() {
        val s = session()
        val stop = AtomicBoolean()
        val failures = CopyOnWriteArrayList<Throwable>()
        fun worker(work: () -> Unit) = Thread { try { while (!stop.get()) work() } catch (e: Throwable) { failures += e } }.also { it.start() }
        val all = listOf(
            worker { s.accel(1, 0f, 0f, 9f); s.gyro(1, 0f, 0f, 0f); s.gps(fix) },
            worker { s.picture(testFrame()); s.tick(); s.second(1.0, false); s.moment(1.0, null, fix, 0f) },
            worker { s.zeroTilt(); s.goBack(true); s.way(); s.ground(); s.record(true); Thread.sleep(3) },
        )
        repeat(50) { s.use(it % 2 == 0); if (it % 10 == 0) s.newWay() }
        s.close(keep = false)
        stop.set(true)
        all.forEach { it.join() }
        Thread.sleep(50)
        assertEquals(emptyList<Throwable>(), failures.toList())
        assertFalse(core.on)
        assertFalse(file.exists())
    }
}
