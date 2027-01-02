package com.adasmiles.drive.offroad

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.RecorderState
import com.adasmiles.drive.camera.testFrame
import com.adasmiles.drive.offroad.FakeDrive.Companion.until
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.nio.file.Files
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlin.random.Random

@RunWith(AndroidJUnit4::class)
class SegmentRecorderTest {
    private val root: File = Files.createTempDirectory("offroad").toFile()

    @After fun tidy() { root.deleteRecursively() }

    /** The lines of a file as numbers, without the first. */
    private fun File.table() = readLines().drop(1).map { l -> l.split(',').map { it.replace("inf", "Infinity").replace("nan", "NaN").toDouble() } }
    private fun File.info() = checkNotNull(RecordingNote.read(this))

    /** Every line of frames.csv names the picture that really lies there: its number is written into its pixels. */
    private fun checkPictures(folder: File, d: FakeDrive, trailing: Int = 0) {
        val rows = File(folder, "frames.csv").table()
        val numberAt = d.times.withIndex().associate { it.value to it.index }
        for ((file, lines) in rows.groupBy { it[3].toInt() }) {
            val name = "video_%03d.mp4".format(file)
            assertEquals("$name without gaps", lines.indices.toList(), lines.map { it[4].toInt() })
            val seen = Video.pictures(File(folder, name))
            val times = Video.times(File(folder, name))
            assertTrue("$name has ${seen.size} pictures for ${lines.size} lines", seen.size - lines.size in 0..trailing)
            assertEquals(seen.size, times.size)
            lines.forEachIndexed { i, l ->
                val micros = Math.round(l[0] * 1e6)
                assertEquals("$name picture $i", FakeDrive.number(numberAt.getValue(micros)), FakeDrive.number(seen[i].first, seen[i].second))
                assertEquals(l[0] - lines[0][0], times[i], 2e-6)
            }
        }
    }

    @Test fun `two minutes and ten seconds become three videos and whole lists`() {
        Video.needed()
        val d = FakeDrive(root)
        d.start()
        d.run(130.0)
        assertEquals(RecorderMode.RUNNING, d.recorder.state.mode)
        assertTrue("${d.recorder.state}", d.recorder.state.seconds in 129..130)
        val f = d.stop()
        assertEquals("off again", RecorderState(), d.recorder.state)
        assertEquals("2026-05-28_202640Z", f.name)
        assertEquals(setOf("video_000.mp4", "video_001.mp4", "video_002.mp4", "frames.csv", "accel.csv", "gyro.csv", "gps.csv", "pressure.csv", "slam.csv", "info.json"), f.list()!!.toSet())

        val frames = File(f, "frames.csv").table()
        assertEquals("every picture", d.times.map { it / 1e6 }, frames.map { it[0] })
        assertEquals(listOf(1200, 1200, 200), frames.groupBy { it[3] }.values.map { it.size })
        assertEquals(listOf(0.008, 0.0165), frames[700].subList(1, 3))
        checkPictures(f, d)
        for (i in 0..2) assertEquals("", Video.complaints(File(f, "video_00$i.mp4")))
        assertEquals("h264,64,48,pc,1200", Video.entry(File(f, "video_001.mp4"), "stream=codec_name,width,height,color_range,nb_frames"))

        val accel = File(f, "accel.csv").table()
        assertEquals(26000, accel.size)
        assertTrue("in order", accel.zipWithNext().all { (a, b) -> b[0] - a[0] in 0.0049..0.0051 })
        assertEquals("5000.005000,0.001000,-0.250000,-9.810000", File(f, "accel.csv").readLines()[2])
        assertEquals("5000.001234,0.001000,0.000000,0.000000", File(f, "gyro.csv").readLines()[1])
        assertEquals("5001.000000,48.12345678,-11.50000000,3.250,512.50,nan,4.00,0.500", File(f, "gps.csv").readLines()[1])
        assertEquals("5000.050000,1013.2500", File(f, "pressure.csv").readLines()[1])
        assertEquals("5000.050000,2,0,1.0000,2.0000,-0.5000,1.0000000,0.0000000,0.0000000,0.0000000,3.0000,0.0000,0.0000,0.4000,0.01000,inf", File(f, "slam.csv").readLines()[1])
        assertEquals(listOf(26001, 131, 1301, 2601), listOf("gyro", "gps", "pressure", "slam").map { File(f, "$it.csv").readLines().size })
        // The first lines tell the columns as agreed.
        assertEquals(OffRoadRecorder.SLAM_COLUMNS, File(f, "slam.csv").readLines()[0])
        assertEquals("t,exposure,readout,video,index", File(f, "frames.csv").readLines()[0])
        assertEquals("t,lat,lon,speed,altitude,heading,accuracy,speed_accuracy", File(f, "gps.csv").readLines()[0])

        val info = f.info()
        assertEquals(LostNote(), info.lost)
        assertEquals("stopped", info.end)
        assertEquals(130.0, info.seconds, 0.01)
        assertEquals(listOf(1200, 1200, 200), info.videos.map { it.pictures })
        assertEquals(listOf(5000.05, 5060.05, 5120.05), info.videos.map { it.t0 })
        assertEquals(listOf("2026-05-28T20:26:40Z", "1.1.0", "Test \"phone\"", 1), listOf(info.start, info.app, info.phone, info.format))
        assertEquals(VideoNote("video_000.mp4", 64, 48, 90, LensNote(testFrame(rotation = 90).lens), 5000.05, 1200), info.videos[0])
        assertEquals("one key picture was asked for per file", listOf(5060.05, 5120.05), d.encoders.single().keysAsked.map { it / 1e6 })
    }

    @Test fun `pictures the chip left out are not listed`() {
        Video.needed()
        val d = FakeDrive(root)
        d.make = { w, h -> PcmEncoder(w, h).apply { refuses = { it % 7 == 3 }; swallows = { it % 11 == 5 }; rounds = { it % 3 * 700L - 700 } } }
        d.start()
        d.run(65.0)
        val f = d.stop()
        val left = d.times.indices.filter { it % 7 != 3 && it % 11 != 5 }
        assertEquals(left.map { d.times[it] / 1e6 }, File(f, "frames.csv").table().map { it[0] })
        assertEquals((1300 - left.size).toLong(), f.info().lost.picturesChip)
        checkPictures(f, d)
    }

    @Test fun `a hot phone pauses everything and goes on in a new file`() {
        Video.needed()
        val d = FakeDrive(root)
        d.start()
        d.run(10.0)
        d.recorder.pause(true)
        d.recorder.pause(true)
        until("the chip is given back") { d.encoders.single().closed && d.recorder.state.mode == RecorderMode.PAUSED_HOT }
        d.run(30.0, wait = false)
        assertEquals("only what was recorded counts", 10, d.recorder.state.seconds)
        d.recorder.pause(false)
        until("it goes on") { d.recorder.state.mode == RecorderMode.RUNNING }
        Thread.sleep(30)
        d.run(5.0)
        val f = d.stop()
        assertEquals(15.0, f.info().seconds, 0.01)
        assertEquals(listOf(PauseNote(5010.0, 5040.0)), f.info().pauses)
        for (t in listOf("accel", "gyro", "gps", "slam", "pressure")) assertTrue(t, File(f, "$t.csv").table().none { it[0] in 5010.01..5039.9 })
        assertEquals(listOf(200, 100), f.info().videos.map { it.pictures })
        assertEquals(LostNote(), f.info().lost)
        checkPictures(f, d)
    }

    @Test fun `who begins while the phone is hot waits`() {
        val d = FakeDrive(root)
        d.recorder.pause(true)
        d.start()
        assertEquals(RecorderMode.PAUSED_HOT, d.recorder.state.mode)
        d.run(2.0, wait = false)
        d.recorder.pause(false)
        until("it goes on") { d.recorder.state.mode == RecorderMode.RUNNING }
        Thread.sleep(30)
        d.run(3.0)
        val f = d.stop()
        assertEquals(listOf(PauseNote(5000.0, 5002.0)), f.info().pauses)
        assertEquals(60, File(f, "frames.csv").table().size)
    }

    @Test fun `a pause right after the start counts`() {
        val d = FakeDrive(root)
        d.recorder.start(RecordingInfo("", "", 0))
        d.recorder.pause(true)
        until("it pauses") { d.recorder.state.run { mode == RecorderMode.PAUSED_HOT && bytes > 0 } }
        d.run(3.0, wait = false)
        d.recorder.stop()
        until("it has ended") { Thread.getAllStackTraces().keys.none { it.name == "miles-recorder" } }
        assertEquals("nothing was recorded, nothing stays", 0, root.list()!!.size)
    }

    @Test fun `it ends by itself at the longest time, the largest size and on a full phone`() {
        fun RecorderParts.limited(seconds: Int = 7200, bytes: Long = 8_000_000_000) = RecorderParts(encoders, nanos, thread, seconds, bytes, minFree, stepMs)
        var free = 50_000_000_000
        val long = FakeDrive(File(root, "a"), { limited(seconds = 20) })
        val large = FakeDrive(File(root, "b"), { limited(bytes = 1_000_000) })
        val full = FakeDrive(File(root, "c"), freeBytes = { free })
        for (d in listOf(long, large, full)) {
            d.start()
            d.run(19.0)
            if (d === full) free = 1_999_999_999
            until("full") { d.run(0.05, wait = false); d.recorder.state.mode == RecorderMode.FULL }
            val told = d.recorder.state
            d.run(1.0, wait = false)
            assertEquals("nothing more is counted", told, d.recorder.state)
            assertEquals(1, d.folders.list().size)
            val info = d.root.listFiles()!!.single().info()
            assertTrue("${info.end}", info.end in listOf("longest time reached", "largest size reached", "no room left"))
            d.recorder.stop()
            assertEquals(RecorderMode.OFF, d.recorder.state.mode)
        }
        assertEquals(20, long.folders.list().single().seconds)
        assertTrue("${large.folders.list().single()}", large.folders.list().single().bytes in 1_000_000..1_200_000)
        // And it does not even begin.
        full.recorder.start(RecordingInfo("", "", 0))
        until("full") { full.recorder.state == RecorderState(RecorderMode.FULL) }
        assertEquals(1, full.folders.list().size)
    }

    @Test fun `nobody waits for a slow chip, and every loss is counted`() {
        val d = FakeDrive(root)
        val stuck = CountDownLatch(1)
        d.make = { w, h -> PcmEncoder(w, h).apply { before = { stuck.await() } } }
        d.start()
        var longest = 0L
        fun timed(work: () -> Unit) { val t = System.nanoTime(); work(); longest = maxOf(longest, System.nanoTime() - t) }
        timed { d.run(60.0, wait = false) }
        assertTrue("one minute of data took ${longest / 1_000_000} ms", longest < 10_000_000_000)
        stuck.countDown()
        until("the queue is empty") { d.encoders.single().count == 6 && d.recorder.state.bytes > 300_000 }
        d.run(1.0)
        val f = d.stop()
        val lost = f.info().lost
        assertEquals("all but the six that had room", 1194, lost.picturesBusy)
        assertEquals(1220L, lost.picturesBusy + File(f, "frames.csv").table().size)
        val lines = listOf("accel", "gyro", "gps", "pressure", "slam").sumOf { File(f, "$it.csv").table().size }
        assertEquals(2 * 200 * 61 + 61 + 610 + 1220L, lost.numbers + lines)
        assertTrue("$lost", lost.numbers > 10_000)
    }

    @Test fun `a chip that stumbles goes on in a new file, a broken one ends the recording`() {
        val d = FakeDrive(root)
        d.make = { w, h -> PcmEncoder(w, h).apply { if (d.encoders.isEmpty()) fails = { it == 30 } } }
        d.start()
        d.pace = 1
        d.run(10.0, wait = false)
        val f = d.stop()
        assertEquals(2, d.encoders.size)
        assertEquals(2, f.info().videos.size)
        assertEquals("stopped", f.info().end)
        assertEquals("nothing is missing in the other lists", 2000, File(f, "accel.csv").table().size)
        assertEquals(200L, File(f, "frames.csv").table().size + f.info().lost.run { picturesChip + picturesBusy })

        val b = FakeDrive(File(root, "broken"))
        b.make = { w, h -> PcmEncoder(w, h).apply { fails = { true } } }
        b.start()
        until("it gives up") { b.run(0.05, wait = false); b.recorder.state.mode == RecorderMode.FAILED }
        assertEquals(3, b.encoders.size)
        assertTrue(b.encoders.all { it.closed })
        val info = b.root.listFiles()!!.single().info()
        assertEquals("the video chip does not work", info.end)
        assertEquals(emptyList<VideoNote>(), info.videos)
    }

    @Test fun `a folder that disappears ends the recording without a crash`() {
        val d = FakeDrive(root)
        d.start()
        d.run(1.0)
        root.deleteRecursively()
        until("it notices") { d.run(1.0, wait = false); d.recorder.state.mode == RecorderMode.FAILED }
        d.recorder.stop()
    }

    @Test fun `a turned phone begins a new file`() {
        Video.needed()
        val d = FakeDrive(root)
        d.start()
        d.run(3.0)
        d.rotation = 0
        d.run(3.0)
        val f = d.stop()
        assertEquals(listOf(90 to 60, 0 to 60), f.info().videos.map { it.rotation to it.pictures })
        // ffmpeg counts the other way round.
        assertEquals("-90", Video.entry(File(f, "video_000.mp4"), "stream_side_data=rotation"))
        assertEquals("", Video.entry(File(f, "video_001.mp4"), "stream_side_data=rotation"))
        checkPictures(f, d)
    }

    @Test fun `a camera that rested begins a new file`() {
        Video.needed()
        val d = FakeDrive(root)
        d.start()
        d.run(2.0)
        d.run(20.0, pictures = false)
        d.run(2.0)
        val f = d.stop()
        assertEquals(listOf(5000.05 to 40, 5022.05 to 40), f.info().videos.map { it.t0 to it.pictures })
        assertEquals("numbers go on", 4800, File(f, "accel.csv").table().size)
        checkPictures(f, d)
    }

    @Test fun `the camera thread only copies`() {
        val d = FakeDrive(root)
        d.make = { _, _ -> PcmEncoder(16, 16) }
        d.start()
        val large = testFrame(width = 1280, height = 960)
        val took = (1..300).map { i ->
            val f = com.adasmiles.drive.camera.Frame(d.nanos + i * 50_000_000L, large.y, large.u, large.v, large.yStride, large.uvStride, large.uvStep, 1280, 960, 90, large.lens)
            Thread.sleep(2)
            val t = System.nanoTime(); d.recorder.picture(f); System.nanoTime() - t
        }.sorted()
        println("MEASURED 1280 x 960 on this computer: ${took[150] / 1000} us in the middle, ${took[297] / 1000} us for 99 %")
        assertTrue("${took[150]} ns", took[150] < 10_000_000)
        d.recorder.stop()
    }

    @Test fun `off means no thread and no file`() {
        val d = FakeDrive(root)
        d.run(2.0, wait = false)
        d.recorder.stop(); d.recorder.close(); d.recorder.pause(true); d.recorder.pause(false)
        assertEquals(0, root.list()!!.size)
        assertTrue(Thread.getAllStackTraces().keys.none { it.name == "miles-recorder" })
        d.start()
        d.recorder.start(RecordingInfo("", "", 0))
        d.run(1.0)
        d.stop()
        assertEquals("a second touch changes nothing", 1, root.list()!!.size)
        d.recorder.start(RecordingInfo("", "", 0)); d.recorder.stop()
        d.recorder.start(RecordingInfo("", "", 0)); d.recorder.close()
        until("both have ended") { Thread.getAllStackTraces().keys.none { it.name == "miles-recorder" } }
        assertEquals("nothing was recorded, nothing stays", 1, root.list()!!.size)
    }

    @Test fun `many threads at once lose nothing`() {
        val d = FakeDrive(root)
        d.start()
        val n = 20_000
        val feeds = listOf<(Int) -> Unit>(
            { d.recorder.accel(it * 1000L, it.toFloat(), 0f, 0f) }, { d.recorder.gyro(it * 1000L, it.toFloat(), 0f, 0f) },
            { d.recorder.pressure(it * 1000L, it.toFloat()) }, { d.recorder.slam(DoubleArray(16) { _ -> it * 1e-6 }) },
        )
        val threads = feeds.map { feed -> thread { repeat(n) { feed(it); if (it % 50 == 0) Thread.sleep(1) } } }
        d.run(3.0, wait = false)
        threads.forEach { it.join() }
        d.recorder.slam(DoubleArray(3))
        val f = d.stop()
        assertEquals("only the line that made no sense", 1, f.info().lost.numbers)
        for (t in listOf("accel", "gyro", "pressure", "slam")) {
            val own = File(f, "$t.csv").table().filter { it[0] < 4000 }
            assertEquals(t, List(n) { it / 1e6 }, own.map { it[0] })
        }
    }

    @Test fun `a killed process loses no more than two seconds`() {
        Video.needed()
        val said = File(root, "said.txt")
        val process = ProcessBuilder(File(System.getProperty("java.home"), "bin/java").path, "-Xmx300m", "-cp", System.getProperty("java.class.path"), Victim::class.java.name, root.path)
            .redirectErrorStream(true).redirectOutput(said).start()
        fun reached() = (said.readText().substringBeforeLast('\n').substringAfterLast('\n').toDoubleOrNull() ?: FakeDrive.START) - FakeDrive.START
        until("90 seconds are recorded") { check(process.isAlive) { said.readText() }; reached() >= 90 }
        // Never at the same place between two writes.
        Thread.sleep(Random.nextLong(200))
        process.destroyForcibly()
        assertTrue("it is dead", process.waitFor(10, TimeUnit.SECONDS))
        val reached = reached()
        val folder = root.listFiles()!!.single { it.isDirectory }
        assertNull("it had no time for an end", folder.info().end)

        // Before anything was repaired: both videos can be opened already.
        assertEquals(1200, Video.pictures(File(folder, "video_000.mp4")).size)
        assertTrue(Video.pictures(File(folder, "video_001.mp4")).size > 500)

        val list = RecordingFolders(root).list().single()
        assertTrue("$list", list.seconds in reached.toInt() - 2..reached.toInt() + 1)
        for (t in Table.entries) {
            val text = File(folder, t.file).readText()
            assertTrue("${t.file} ends with a whole line", text.endsWith("\n"))
            val rows = File(folder, t.file).table()
            assertTrue(t.file, rows.all { it.size == t.columns.split(',').size })
            assertTrue("${t.file} up to ${rows.last()[0]} of ${5000 + reached}", rows.last()[0] > 5000 + reached - 2)
        }
        val info = folder.info()
        assertEquals("killed", info.end)
        assertEquals(listOf("video_000.mp4", "video_001.mp4"), info.videos.map { it.file })
        // The times of the pictures are known: the n-th came n / 20 seconds after the start.
        val d = FakeDrive(File(root, "unused"))
        repeat(2000) { d.times += 5_000_050_000L + it * 50_000 }
        checkPictures(folder, d, trailing = 25)
        for (v in info.videos) {
            assertEquals("${v.pictures}", Video.entry(File(folder, v.file), "stream=nb_frames"))
            assertEquals("", Video.complaints(File(folder, v.file)))
        }
        val lost = (reached - (File(folder, "frames.csv").table().last()[0] - 5000)).coerceAtLeast(0.0)
        println("MEASURED killed at ${"%.2f".format(java.util.Locale.ROOT, reached)} s (${info.videos.map { it.pictures }}): ${"%.2f".format(java.util.Locale.ROOT, lost)} s of pictures lost")
        assertFalse(File(root, "unused").exists())
    }
}
