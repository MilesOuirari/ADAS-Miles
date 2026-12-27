package com.adasmiles.drive.sensors

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.cos
import kotlin.math.sin

class MountAxesTest {
    private val turns = listOf(0, 90, 180, 270)
    private fun camera(x: Float, y: Float, z: Float, turn: Int) = FloatArray(3).also { MountAxes.toCamera(x, y, z, turn, it) }

    /** What the accelerometer measures at rest: "up", in phone axes, for each position in the holder. */
    private val upOfPhone = mapOf(0 to floatArrayOf(0f, 1f, 0f), 90 to floatArrayOf(1f, 0f, 0f), 180 to floatArrayOf(0f, -1f, 0f), 270 to floatArrayOf(-1f, 0f, 0f))

    @Test fun `a phone at rest measures minus g on the down axis in every position`() {
        for ((turn, up) in upOfPhone) {
            val a = camera(up[0] * 9.81f, up[1] * 9.81f, up[2] * 9.81f, turn)
            assertArrayEquals("turn $turn", floatArrayOf(0f, 0f, -9.81f), a, 1e-5f)
        }
    }

    @Test fun `the back camera looks along minus z`() {
        for (turn in turns) assertArrayEquals(floatArrayOf(1f, 0f, 0f), camera(0f, 0f, -1f, turn), 0f)
    }

    @Test fun `axes stay right handed, so turning rates keep their sign`() {
        for (turn in turns) {
            // Columns: images of the phone's x, y, z.
            val x = camera(1f, 0f, 0f, turn); val y = camera(0f, 1f, 0f, turn); val z = camera(0f, 0f, 1f, turn)
            val cross = floatArrayOf(x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0])
            assertArrayEquals("turn $turn", z, cross, 0f)
        }
    }

    @Test fun `a right turn of the car is a positive rate around the down axis`() {
        // Clockwise from above = negative around "up", whatever phone axis that is.
        for ((turn, up) in upOfPhone) {
            val g = camera(-0.3f * up[0], -0.3f * up[1], -0.3f * up[2], turn)
            assertArrayEquals("turn $turn", floatArrayOf(0f, 0f, 0.3f), g, 1e-6f)
        }
    }

    @Test fun `picture and sensors agree on what is right and down`() {
        // A back camera with the usual orientation of 90 degrees: the buffer's right edge points to the
        // phone's bottom (-y), its lower edge to the phone's left (-x).
        val bufferRight = floatArrayOf(0f, -1f, 0f)
        val bufferDown = floatArrayOf(-1f, 0f, 0f)
        for (turn in turns) {
            val r = Math.toRadians(MountAxes.bufferRotation(90, turn).toDouble())
            // Turning the picture clockwise by r: its new right is where the buffer had (cos r, -sin r).
            val right = FloatArray(3) { (cos(r) * bufferRight[it] - sin(r) * bufferDown[it]).toFloat() }
            val down = FloatArray(3) { (sin(r) * bufferRight[it] + cos(r) * bufferDown[it]).toFloat() }
            assertArrayEquals("right at $turn", floatArrayOf(0f, 1f, 0f), camera(right[0], right[1], right[2], turn), 1e-6f)
            assertArrayEquals("down at $turn", floatArrayOf(0f, 0f, 1f), camera(down[0], down[1], down[2], turn), 1e-6f)
        }
    }

    @Test fun `buffer rotation for usual and unusual sensors`() {
        assertEquals(listOf(90, 0, 270, 180), turns.map { MountAxes.bufferRotation(90, it) })
        assertEquals(listOf(270, 180, 90, 0), turns.map { MountAxes.bufferRotation(270, it) })
        assertEquals(listOf(0, 270, 180, 90), turns.map { MountAxes.bufferRotation(0, it) })
    }

    private class Holder(initial: Int) {
        val turn = MountTurn(initial)
        var t = 100.0
        var changes = 0
        fun hold(ax: Float, ay: Float, az: Float, seconds: Double) = repeat((seconds * 100).toInt()) { t += 0.01; if (turn.update(t, ax, ay, az)) changes++ }
    }

    @Test fun `gravity corrects a wrong display rotation at once`() {
        val h = Holder(0)
        h.hold(9.6f, 0.4f, 1.5f, 0.4)
        assertEquals(90, h.turn.degrees)
        assertEquals(1, h.changes)
    }

    @Test fun `bends and braking do not turn the picture`() {
        val h = Holder(90)
        h.hold(9.8f, 0f, 1f, 2.0)
        h.hold(9.8f, 9f, 1f, 3.0)     // 0.9 g sideways for three seconds
        h.hold(9.8f, -9f, -8f, 3.0)
        assertEquals(90, h.turn.degrees)
        assertEquals(0, h.changes)
    }

    @Test fun `turning the holder is followed after a moment`() {
        val h = Holder(90)
        h.hold(9.8f, 0f, 1f, 2.0)
        h.hold(0f, 9.8f, 1f, 1.0)
        assertEquals("too early", 90, h.turn.degrees)
        h.hold(0f, 9.8f, 1f, 1.5)
        assertEquals(0, h.turn.degrees)
        assertEquals(1, h.changes)
    }

    @Test fun `a phone lying flat keeps the last position`() {
        val h = Holder(270)
        h.hold(-9.8f, 0f, 0f, 1.0)
        h.hold(0.5f, 0.3f, 9.8f, 10.0)
        assertEquals(270, h.turn.degrees)
    }

    @Test fun `samples are joined and need a fresh gyroscope`() {
        val got = mutableListOf<Triple<Long, FloatArray, FloatArray>>()
        val m = ImuMerger(MountTurn(90), hasGyroscope = true) { t, a, g -> got += Triple(t, a.clone(), g.clone()) }
        m.accelerometer(1_000_000_000, 9.81f, 0f, 0f)
        assertTrue("no turning rate yet", got.isEmpty())
        m.gyroscope(1_005_000_000, -0.2f, 0f, 0f)
        m.accelerometer(1_010_000_000, 9.81f, 0f, 0f)
        assertEquals(1, got.size)
        assertArrayEquals(floatArrayOf(0f, 0f, -9.81f), got[0].second, 1e-5f)
        assertArrayEquals(floatArrayOf(0f, 0f, 0.2f), got[0].third, 1e-5f)
        m.accelerometer(1_300_000_000, 9.81f, 0f, 0f)
        assertEquals("gyroscope silent for 0.3 s", 1, got.size)
    }

    @Test fun `without gyroscope the turning rate from GPS is used`() {
        var g = FloatArray(0)
        val m = ImuMerger(MountTurn(0), hasGyroscope = false) { _, _, gyro -> g = gyro.clone() }
        m.substituteYaw = 0.12f
        m.accelerometer(1_000_000_000, 0f, 9.81f, 0f)
        assertArrayEquals(floatArrayOf(0f, 0f, 0.12f), g, 0f)
    }

    @Test fun `shaking tells a running car from a parked one`() {
        val still = ShakeMeter()
        val driving = ShakeMeter()
        repeat(1000) {
            still.add(0.02f * sin(it * 1.7f), 9.81f, 0f)
            driving.add(0f, 9.81f + 0.8f * sin(it * 0.9f), 0f)
        }
        assertTrue("${still.level}", still.level < 0.05f)
        assertTrue("${driving.level}", driving.level > 0.4f)
        assertFalse(driving.level.isNaN())
    }
}
