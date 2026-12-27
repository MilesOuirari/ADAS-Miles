package com.adasmiles.app

import org.junit.Assert.assertEquals
import org.junit.Test

class PaceTest {
    private var now = 1_000_000_000L

    /** Draws for some seconds at a steady rate, as the surface does. */
    private fun Pace.draw(seconds: Double, rate: Double, wanted: Int = 60) {
        val step = (1e9 / rate).toLong()
        repeat((seconds * rate).toInt()) { now += step; picture(now, wanted, pause = step > 500_000_000L) }
    }

    @Test fun `a fast phone keeps the full quality`() {
        val p = Pace()
        p.draw(60.0, 60.0)
        assertEquals(0, p.step)
        assertEquals(1, p.detail(1))
        assertEquals(60, p.rate(60))
    }

    @Test fun `a slow phone first loses the reflections, then half the pictures, and stays there`() {
        val p = Pace()
        p.draw(8.0, 38.0)
        assertEquals(1, p.step)
        assertEquals(0, p.detail(1))
        assertEquals(60, p.rate(60))
        p.draw(8.0, 38.0)
        assertEquals(2, p.step)
        assertEquals(30, p.rate(60))
        p.draw(60.0, 30.0)
        assertEquals(2, p.step)
    }

    @Test fun `one short hiccup changes nothing`() {
        val p = Pace()
        repeat(5) { p.draw(12.0, 60.0); p.draw(2.0, 20.0) }
        assertEquals(0, p.step)
    }

    @Test fun `pages with 30 pictures per second are judged by 30`() {
        val p = Pace()
        p.draw(30.0, 30.0, wanted = 30)
        assertEquals(0, p.step)
    }

    @Test fun `hidden time does not count as slow`() {
        val p = Pace()
        repeat(10) { p.draw(2.0, 60.0); now += 20_000_000_000L; p.picture(now, 60, pause = true) }
        assertEquals(0, p.step)
    }
}
