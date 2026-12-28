package com.adasmiles.engine

import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.Sight
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.DataInputStream
import java.io.File
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicReference
import kotlin.concurrent.thread
import kotlin.math.abs

/**
 * The real C++ engine behind its Kotlin classes, on the desktop:
 *
 *     cmake -S mobile/core -B jni -DMILES_LITERT_DIR=<...> -DMILES_JNI=ON -DMILES_TESTS=OFF && cmake --build jni
 *     ./gradlew :native:testDebugUnitTest -Pmiles.desktop=<absolute path of jni>
 *
 * With MILES_DRIVES=<folder with recorded drives> and ffmpeg also a real drive with camera pictures.
 */
class EngineTest {
    @get:Rule val folder = TemporaryFolder()

    @Before fun library() = assumeTrue("libmiles.so for the desktop was not given", System.getProperty("miles.desktop") != null)

    private fun nanos(seconds: Double) = (seconds * 1e9).toLong()

    /** Straight on level ground at a steady speed. */
    private fun Engine.cruise(from: Double, to: Double, speed: Float, limit: (Double) -> Unit = {}) {
        var t = from
        var n = 0
        while (t < to) {
            imu(nanos(t), 0f, 0f, -9.81f, 0f, 0f, 0f)
            if (n % 100 == 0) gps(nanos(t), 50.0 + (t - from) * speed / 111_000, 7.0, 60f, speed, 0f, 4f, 0.3f)
            if (n % 10 == 0) limit(t)
            t += 0.01
            n++
        }
    }

    private fun picture(engine: Engine, t: Double, width: Int = 64, height: Int = 48, bytes: Int = width * height, chroma: Int = width * height / 4, stride: Int = width) =
        engine.picture(nanos(t), ByteBuffer.allocateDirect(bytes), ByteBuffer.allocateDirect(chroma), ByteBuffer.allocateDirect(chroma), stride, width / 2, 1, width, height, 0, 60f, 60f, 32f, 24f)

    @Test fun `the demo shows a believable drive`() = Demo().use { demo ->
        val all = (0..1200).map { demo.reading(it * 0.1)!! }
        assertTrue(all.all { it.demo && it.speed!! in 0f..60f && it.sight == Sight.GOOD })
        assertEquals("time comes back unchanged", 60.0, all[600].time, 1e-6)
        assertTrue("traffic", all.count { it.roadUsers.isNotEmpty() } > 600)
        assertTrue("a limit", all.any { it.limit is Limit.Kmh })
        assertTrue("a warning", all.any { it.alert.level >= AlertLevel.CAUTION })
        for (r in all) for (u in r.roadUsers) assertTrue("$u", u.ahead in -300f..300f && u.right in -60f..60f)
        for (r in all) r.leadDistance?.let { assertTrue("$it m", it in 0f..300f) }
        assertTrue("which way they face", all.sumOf { r -> r.roadUsers.count { it.heading != null } } > 1000)
        assertTrue("without a picture there is nothing to draw over it", all.all { r -> r.lights.isEmpty() && r.roadUsers.all { it.solid == null } })
    }

    @Test fun `speed and place come from GPS and motion sensors`() = Engine().use { e ->
        e.start(DriveNets(), 2)
        e.configure(CarProfile(name = "Test"), Settings())
        e.cruise(1000.0, 1020.0, 25f)
        val r = e.reading(1020.0)!!
        assertEquals(25f, r.speed!!, 0.5f)
        assertEquals(50.0 + 20 * 25.0 / 111_000, r.latitude!!, 0.0003)
        assertTrue(r.gpsOk && !r.demo)
        assertNull("no camera, no vehicle", r.leadDistance)
        assertEquals(Limit.Unknown, r.limit)
    }

    /** elapsedRealtime of a phone that was switched on 200 days ago. */
    @Test fun `works on a phone that has been on for months`() = Engine().use { e ->
        val t = 200 * 86_400.0
        e.start(DriveNets(), 2)
        e.configure(CarProfile(name = "Test"), Settings())
        e.cruise(t, t + 20, 25f)
        assertEquals(25f, e.reading(t + 20)!!.speed!!, 0.5f)
    }

    @Test fun `wrong picture sizes are refused, not read`() = Engine().use { e ->
        assertFalse("buffer too small", picture(e, 1.0, bytes = 100))
        assertFalse("chroma too small", picture(e, 1.1, chroma = 10))
        assertFalse("stride smaller than the width", picture(e, 1.2, stride = 10))
        assertFalse("no size", picture(e, 1.3, width = 0, height = 0, bytes = 10, chroma = 10))
        assertFalse("not direct", e.picture(1, ByteBuffer.allocate(4000), ByteBuffer.allocate(1000), ByteBuffer.allocate(1000), 64, 32, 1, 64, 48, 0, 60f, 60f, 32f, 24f))
    }

    @Test fun `a missing model is an answer, not a crash`() = Engine().use { e ->
        assertFalse(e.start(DriveNets("/nowhere/detector.tflite", scene = "/nowhere/scene.tflite"), 2))
        assertNull("nothing measured yet", e.reading(1.0))
        // Speed and trip work all the same.
        e.cruise(1.0, 10.0, 15f)
        assertEquals(15f, e.reading(10.0)!!.speed!!, 0.5f)
    }

    @Test fun `chips are tried, chosen and named`() {
        val state = folder.newFolder("chips").path
        val model = File("../../core/tests/base/small.tflite").path
        Networks.setHost("/nowhere", state, "test")
        assertTrue(Networks.needsTrial(model))
        assertTrue(Networks.results(model).isEmpty())
        val all = Networks.trial(model, 1, 0.05f, true)
        assertFalse(Networks.needsTrial(model))
        val kept = Networks.results(model)                // times are rounded in the file
        assertEquals(all.map { listOf(it.net, it.way, it.chosen, it.problem) }, kept.map { listOf(it.net, it.way, it.chosen, it.problem) })
        assertEquals("a desktop has nothing else", listOf(true), all.filter { it.chosen }.map { it.way.startsWith("CPU") && it.ms > 0 && it.problem.isEmpty() })
        assertTrue("$all", all.filter { "CPU" !in it.way }.all { it.problem.isNotEmpty() })
        val together = Networks.together(listOf(Networks.Load(model, 50f), Networks.Load("/nowhere/x.tflite", 5f, onCpu = true)), 1, 0.5f)
        assertEquals(listOf("small.tflite"), together.map { it.net })
        assertEquals(50f, together.single().perSecond, 15f)
        Networks.forget(model)
        assertTrue(Networks.needsTrial(model))
        Networks.stopTrial(true)
        Networks.trial(model, 1, 0.05f, true)
        assertTrue("stopped before anything was found out", Networks.needsTrial(model))
        Networks.stopTrial(false)
        assertTrue("nothing is open", Networks.atWork().isEmpty())
    }

    @Test fun `a trip is recorded, opened again and shared without places`() {
        val file = File(folder.root, "Fahrt ä.miles").path
        Engine().use { e ->
            e.start(DriveNets(), 2)
            e.configure(CarProfile(name = "Test"), Settings())
            assertTrue(e.startTrip(file, "{\"car\":\"Käfer 🚗\"}"))
            e.cruise(50.0, 80.0, 20f) { t -> e.reading(t) }
            assertTrue(e.stopTrip())
            assertFalse("only once", e.stopTrip())
        }
        RecordedTrip.open(file)!!.use { trip ->
            assertEquals(30f, trip.duration, 1.5f)
            assertEquals("{\"car\":\"Käfer 🚗\"}", trip.info)
            val r = trip.reading(20.0)!!
            assertEquals(20f, r.speed!!, 0.6f)
            assertNotNull(r.latitude)
            assertEquals("only that the camera saw nothing", setOf(AlertKind.LIMITED_VIEW), trip.moments().map { it.kind }.toSet())
        }
        val shared = File(folder.root, "shared.miles").path
        assertTrue(RecordedTrip.export(file, shared, keepPlaces = false))
        RecordedTrip.open(shared)!!.use { trip ->
            assertEquals(20f, trip.reading(20.0)!!.speed!!, 0.6f)
            assertNull(trip.reading(20.0)!!.latitude)
        }
        assertNull(RecordedTrip.open(File(folder.root, "missing").path))
        assertNull("not a trip", RecordedTrip.open(File(folder.root, "text").apply { writeText("hello ".repeat(100)) }.path))
    }

    @Test fun `closing while others read is safe`() {
        repeat(30) {
            val demo = Demo(it)
            val failure = AtomicReference<Throwable>()
            val readers = List(3) { thread { runCatching { repeat(3000) { k -> demo.reading(k * 0.01) } }.onFailure(failure::set) } }
            demo.close()
            demo.close()
            readers.forEach(Thread::join)
            assertNull(failure.get())
            assertNull("closed", demo.reading(1.0))
        }
    }

    @Test fun `a real drive with camera pictures`() {
        val drives = System.getenv("MILES_DRIVES") ?: ""
        assumeTrue("MILES_DRIVES is not set", drives.isNotEmpty())
        val drive = File(drives).listFiles()!!.filter { it.isDirectory }.minBy { it.name }
        fun table(name: String) = File(drive, name).readLines().drop(1).map { l -> l.split(',').map { it.toDouble() } }
        val frames = table("frames.csv")
        val imu = table("imu.csv")
        val gps = table("gps.csv")
        val truth = table("truth_speed.csv")
        val width = 1164
        val height = 874
        fun net(name: String) = File("../../models/bundled/$name.tflite").path
        val file = File(folder.root, "drive.miles").path
        val seen = mutableListOf<Reading>()
        val video = ProcessBuilder("ffmpeg", "-nostdin", "-v", "error", "-f", "hevc", "-i", File(drive, "video.hevc").path, "-f", "rawvideo", "-pix_fmt", "yuv420p", "-")
            .redirectError(File("/dev/null")).start()
        Engine().use { e ->
            assertTrue(e.start(DriveNets(net("users"), facing = net("facing"), scene = net("scene"), closerLooks = 2), 2))
            e.configure(CarProfile(name = "Test"), Settings())
            assertTrue(e.startTrip(file, ""))
            val y = ByteBuffer.allocateDirect(width * height)
            val u = ByteBuffer.allocateDirect(width * height / 4)
            val v = ByteBuffer.allocateDirect(width * height / 4)
            var i = 0
            var g = 0
            DataInputStream(video.inputStream.buffered(1 shl 20)).use { input ->
                val bytes = ByteArray(width * height * 3 / 2)
                for ((n, f) in frames.take(800).withIndex()) {
                    input.readFully(bytes)
                    val t = f[0]
                    while (i < imu.size && imu[i][0] <= t) imu[i++].let { r -> e.imu(nanos(r[0]), r[1].toFloat(), r[2].toFloat(), r[3].toFloat(), r[4].toFloat(), r[5].toFloat(), r[6].toFloat()) }
                    while (g < gps.size && gps[g][0] <= t) gps[g++].let { r -> e.gps(nanos(r[0]), r[1], r[2], r[4].toFloat(), r[3].toFloat(), r[5].toFloat(), r[6].toFloat(), r[7].toFloat()) }
                    if (n % 2 != 0) continue
                    y.clear(); u.clear(); v.clear()
                    y.put(bytes, 0, width * height); u.put(bytes, width * height, width * height / 4); v.put(bytes, width * height * 5 / 4, width * height / 4)
                    assertTrue(e.picture(nanos(t), y, u, v, width, width / 2, 1, width, height, 0, 910f, 910f, width / 2f, height / 2f))
                    seen += e.reading(t)!!
                }
            }
            video.destroy()
            assertTrue(e.stopTrip())
        }
        val late = seen.drop(seen.size / 2)
        for (r in late) assertEquals(truth.minBy { abs(it[0] - r.time) }[1].toFloat(), r.speed!!, 1.5f)
        assertTrue("calibrated by ${seen.last().calibration}", seen.last().calibrated)
        assertTrue("vehicles", late.count { it.roadUsers.isNotEmpty() } > late.size * 0.8)
        assertTrue("boxes within the picture", late.all { r -> r.roadUsers.all { it.left in 0f..1f && it.bottom in 0f..1f && it.left < it.rightEdge && it.top < it.bottom } })
        assertTrue("solid boxes", late.sumOf { r -> r.roadUsers.count { it.solid != null } } > late.sumOf { it.roadUsers.size } / 3)
        assertTrue("edges of the road", late.count { it.leftEdge.size > 3 || it.rightEdge.size > 3 } > late.size / 3)
        assertTrue("no emergency on a quiet drive", seen.none { it.alert.level == AlertLevel.CRITICAL })
        println("${drive.name}: ${late.count { it.leadReliable }} of ${late.size} with a distance, ${File(file).length()} bytes, last ${seen.last()}")
        RecordedTrip.open(file)!!.use { trip ->
            assertEquals(40f, trip.duration, 2f)
            assertTrue(trip.reading(30.0)!!.roadUsers.isNotEmpty())
        }
    }
}
