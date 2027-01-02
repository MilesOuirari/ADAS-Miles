package com.adasmiles.engine

import com.adasmiles.contracts.OffRoadPacket
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.CarProfile
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import kotlin.concurrent.thread

/** The off-road mode of the real C++ engine through every door that Kotlin uses. Needs the library like [EngineTest]. */
class OffRoadEngineTest {
    @get:Rule val folder = TemporaryFolder()

    @Before fun library() = assumeTrue("libmiles.so for the desktop was not given", System.getProperty("miles.desktop") != null)

    private fun nanos(seconds: Double) = (seconds * 1e9).toLong()
    private val gray = ByteBuffer.allocateDirect(64 * 48)
    private val colour = ByteBuffer.allocateDirect(64 * 48 / 4)

    /** Level ground, 5 m/s, everything a phone has. */
    private fun Engine.drive(from: Double, to: Double) {
        for (n in 0 until ((to - from) * 200).toInt()) {
            val t = from + n * 0.005
            offRoad.accel(nanos(t), 0f, 0f, -9.81f)
            offRoad.gyro(nanos(t + 0.001), 0f, 0f, 0f)
            if (n % 2 == 0) imu(nanos(t), 0f, 0f, -9.81f, 0f, 0f, 0f)
            if (n % 20 == 0) pressure(nanos(t), 900f)
            if (n % 200 == 0) gps(nanos(t), 50.0 + (t - from) * 5 / 111_000, 7.0, 60f, 5f, 0f, 4f, 0.3f)
            if (n % 10 == 0) picture(nanos(t), gray, colour, colour, 64, 32, 1, 64, 48, 0, 60f, 60f, 32f, 24f, 8_000_000, 20_000_000)
        }
    }

    private fun Engine.silent(t: Double) {
        assertNull(offRoad.at(nanos(t)))
        assertNull(offRoad.slamRow(nanos(t)))
        assertNull(offRoad.way(null))
        assertNull(offRoad.ground(nanos(t)))
        assertNull(offRoad.kept())
        assertFalse(offRoad.zeroTilt(nanos(t)))
        offRoad.goBack(true)
        offRoad.accel(nanos(t), 0f, 0f, -9.8f)
        offRoad.stop(keepWay = true)
    }

    @Test fun `off is silent, also after closing`() {
        val e = Engine()
        e.silent(1.0)
        e.close()
        e.silent(1.0)
        assertFalse(e.offRoad.start("", false, "", null, 1))
    }

    @Test fun `the drive goes on as usual while the mode is on`() = Engine().use { e ->
        e.start(DriveNets(), 2)
        e.configure(CarProfile(name = "Test"), Settings())
        assertTrue("no ground network is no reason to fail", e.offRoad.start(File(folder.root, "way.bin").path, false, "/nowhere/ground.tflite", floatArrayOf(1f, 2f), 1))
        e.drive(1000.0, 1020.0)
        assertEquals(5f, e.reading(1020.0)!!.speed!!, 0.5f)
        e.offRoad.at(nanos(1020.0))?.let { m ->
            for (v in listOf(m.side, m.nose)) if (v != null) assertEquals("level", 0f, v, 3f)
            assertTrue(m.way.recorded >= 0)
        }
        val kept = e.offRoad.kept()!!
        assertEquals(OffRoadPacket.KEPT, kept.size)
        assertTrue(kept.none { it.isNaN() })
        // What one drive gives back must be good enough for the next one.
        assertTrue(e.offRoad.start("", false, "", kept, 1))
        e.drive(1021.0, 1022.0)
        assertArrayEquals(kept.copyOf(1), e.offRoad.kept()!!.copyOf(1), 0f)
        e.offRoad.stop(keepWay = false)
        e.silent(1022.0)
        assertTrue(e.offRoad.start("", false, "", null, 1))
        e.start(DriveNets(), 2)
        assertNull("a new start of the engine ends it", e.offRoad.kept())
    }

    @Test fun `going back goes on after a break, and the file tells since when`() = Engine().use { e ->
        val file = File(folder.root, "way.bin")
        val before = System.currentTimeMillis()
        e.start(DriveNets(), 2)
        assertTrue(e.offRoad.start(file.path, false, "", null, 1))
        // Where the app reads it: WayFile.kt
        assertTrue(ByteBuffer.wrap(file.readBytes()).order(ByteOrder.LITTLE_ENDIAN).getLong(12) in before..System.currentTimeMillis())
        e.drive(1000.0, 1020.0)
        fun back() = e.offRoad.at(nanos(1020.0))!!.way.goingBack
        assertFalse(back())
        e.offRoad.goBack(true)
        assertTrue(back())
        e.offRoad.stop(keepWay = true)
        assertTrue(e.offRoad.start(file.path, true, "", null, 1))
        e.drive(1020.1, 1020.5)
        assertTrue(e.offRoad.at(nanos(1020.5))!!.way.goingBack)
        e.offRoad.goBack(false)
        assertFalse(e.offRoad.at(nanos(1020.5))!!.way.goingBack)
    }

    @Test fun `switching and closing while everything runs`() {
        val e = Engine()
        e.start(DriveNets(), 2)
        val stop = AtomicBoolean()
        val failure = AtomicReference<Throwable>()
        val clock = System.nanoTime()
        fun now() = 1000.0 + (System.nanoTime() - clock) * 1e-9
        fun worker(work: () -> Unit) = thread { runCatching { while (!stop.get()) work() }.onFailure(failure::set) }
        val workers = listOf(
            worker { e.offRoad.accel(nanos(now()), 0f, 0f, -9.8f); e.offRoad.gyro(nanos(now()), 0f, 0f, 0f); e.imu(nanos(now()), 0f, 0f, -9.8f, 0f, 0f, 0f); Thread.sleep(1) },
            worker { e.picture(nanos(now()), gray, colour, colour, 64, 32, 1, 64, 48, 0, 60f, 60f, 32f, 24f); Thread.sleep(2) },
            worker { e.offRoad.at(nanos(now())); e.offRoad.way(null); e.offRoad.ground(nanos(now())); e.offRoad.zeroTilt(nanos(now())); e.offRoad.kept(); Thread.sleep(3) },
        )
        repeat(20) { assertTrue(e.offRoad.start(File(folder.root, "way.bin").path, it % 3 == 0, "", null, 1)); Thread.sleep(15); if (it % 2 == 0) e.offRoad.stop(it % 4 == 0) }
        e.close()
        stop.set(true)
        workers.forEach(Thread::join)
        assertNull(failure.get())
    }
}
