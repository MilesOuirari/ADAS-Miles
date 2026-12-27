package com.adasmiles.drive.sensors

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class FixFilterTest {
    private val s = 1_000_000_000L
    private val good = RawFix(100 * s, 48.1, 11.5, 520.0, 13.9f, 90f, 4f, 0.3f, 3f)

    @Test fun `a good fix arrives in SI units`() {
        val f = FixFilter(false).accept(good, 100 * s + 50_000_000)!!
        assertEquals(13.9f, f.speed, 0f)
        assertEquals(Math.PI.toFloat() / 2, f.heading, 1e-6f)
        assertEquals(0.3f, f.speedAccuracy, 0f)
        assertEquals(520f, f.altitude, 0f)
    }

    @Test fun `missing values become NaN and never zero`() {
        val f = FixFilter(false).accept(RawFix(100 * s, 48.1, 11.5), 100 * s)!!
        for (v in listOf(f.altitude, f.speed, f.heading, f.accuracy, f.speedAccuracy)) assertTrue(v.isNaN())
    }

    @Test fun `old, future, repeated and backward fixes are dropped`() {
        val f = FixFilter(false)
        assertNull("6 s old", f.accept(good, 106 * s))
        assertNull("from the future", f.accept(good, 99 * s))
        assertNotNull(f.accept(good, 100 * s))
        assertNull("same again", f.accept(good, 100 * s))
        assertNull("older", f.accept(good.copy(nanos = 99 * s), 100 * s))
        assertNotNull(f.accept(good.copy(nanos = 101 * s), 101 * s))
    }

    @Test fun `mock positions count only in test builds`() {
        assertNull(FixFilter(false).accept(good.copy(mock = true), 100 * s))
        assertNotNull(FixFilter(true).accept(good.copy(mock = true), 100 * s))
    }

    @Test fun `nonsense is dropped`() {
        val f = FixFilter(false)
        assertNull(f.accept(good.copy(lat = Double.NaN), 100 * s))
        assertNull(f.accept(good.copy(lat = 91.0), 100 * s))
        assertNull("empty fix", f.accept(good.copy(lat = 0.0, lon = 0.0), 100 * s))
        assertNull("150 m error", f.accept(good.copy(accuracy = 150f), 100 * s))
        assertTrue("400 m/s", f.accept(good.copy(speed = 400f), 100 * s)!!.speed.isNaN())
    }

    @Test fun `a standing or unsure car has no direction`() {
        assertTrue(FixFilter(false).accept(good.copy(speed = 0.5f), 100 * s)!!.heading.isNaN())
        assertTrue(FixFilter(false).accept(good.copy(bearingAccuracy = 60f), 100 * s)!!.heading.isNaN())
    }

    @Test fun `the mixed provider only fills silence of the receiver`() {
        val f = FixFilter(false)
        val mixed = good.copy(satellite = false)
        assertNotNull("alone", f.accept(mixed.copy(nanos = 90 * s), 90 * s))
        assertNotNull(f.accept(good, 100 * s))
        assertNull("beside the receiver", f.accept(mixed.copy(nanos = 101 * s), 101 * s))
        assertNotNull("receiver silent for 3 s", f.accept(mixed.copy(nanos = 103 * s), 103 * s))
    }

    @Test fun `turning rate from two directions, also across north`() {
        val y = YawFromGps()
        fun fix(t: Long, deg: Double) = Fix(t, 48.0, 11.0, 0f, 10f, Math.toRadians(deg).toFloat(), 3f, 0.5f)
        assertEquals(0f, y.update(fix(1 * s, 350.0)), 0f)
        assertEquals(Math.toRadians(20.0).toFloat(), y.update(fix(2 * s, 10.0)), 1e-4f)
        assertEquals(Math.toRadians(-10.0).toFloat(), y.update(fix(3 * s, 0.0)), 1e-4f)
        assertEquals("gap", 0f, y.update(fix(9 * s, 90.0)), 0f)
        assertEquals("no direction", 0f, y.update(fix(10 * s, Double.NaN)), 0f)
    }
}
