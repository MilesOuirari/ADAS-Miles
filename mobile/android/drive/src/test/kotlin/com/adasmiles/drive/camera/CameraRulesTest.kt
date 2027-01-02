package com.adasmiles.drive.camera

import com.adasmiles.contracts.Problem
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class CameraRulesTest {
    private val s = 1_000_000_000L
    private val ms = 1_000_000L

    @Test fun `time stamps reach the common clock`() {
        // The phone slept 500 s since it was switched on.
        val elapsed = 1500 * s; val nano = 1000 * s
        assertEquals(1500 * s - 60 * ms, CameraTime.toElapsed(1500 * s - 60 * ms, true, elapsed, nano))
        assertEquals(1500 * s - 60 * ms, CameraTime.toElapsed(1000 * s - 60 * ms, false, elapsed, nano))
    }

    @Test fun `a wrong claim about the clock is noticed`() {
        val elapsed = 1500 * s; val nano = 1000 * s
        assertEquals(1500 * s - 60 * ms, CameraTime.toElapsed(1000 * s - 60 * ms, true, elapsed, nano))
        assertEquals(1500 * s - 60 * ms, CameraTime.toElapsed(1500 * s - 60 * ms, false, elapsed, nano))
        assertEquals("both impossible: believe the phone", 700 * s, CameraTime.toElapsed(700 * s, true, elapsed, nano))
    }

    @Test fun `middle of the exposure includes the rolling shutter`() {
        assertEquals(1000 + 10 * ms + 8 * ms, CameraTime.middle(1000, 20 * ms, 16 * ms))
        val log = ExposureLog()
        assertEquals("nothing known", 0, log.of(1).shift)
        log.add(1, 10 * ms, 0); log.add(2, 30 * ms, 0)
        assertEquals(5 * ms, log.of(1).shift)
        assertEquals("not known yet: like the latest", 15 * ms, log.of(3).shift)
        repeat(20) { log.add(100L + it, 8 * ms, 4 * ms) }
        assertEquals("long forgotten", 6 * ms, log.of(1).shift)
        assertEquals("both parts go on to the off-road mode", Exposure(8 * ms, 4 * ms), log.of(119))
        log.add(200, -5, Long.MAX_VALUE)
        assertTrue(log.of(200).shift in 0..200 * ms)
    }

    private fun rate(vararg r: Pair<Int, Int>) = PictureRate(r.map { Rate(it.first, it.second) })

    @Test fun `calm rates are preferred`() {
        assertEquals(Rate(15, 20), rate(15 to 15, 15 to 20, 7 to 30, 15 to 30, 30 to 30).rate)
        assertEquals(Rate(20, 20), rate(15 to 20, 20 to 20, 30 to 30).rate)
        assertEquals(Rate(15, 15), rate(15 to 15, 15 to 30, 30 to 30).rate)
        assertEquals(Rate(24, 24), rate(24 to 24, 15 to 30, 30 to 30).rate)
        assertEquals(Rate(30, 30), rate(15 to 30, 30 to 30, 60 to 60).rate)
        assertEquals("too slow ones are never used", Rate(30, 30), rate(1 to 15, 4 to 20, 30 to 30).rate)
        assertNull(rate().rate)
    }

    @Test fun `darkness shortens the exposure and daylight calms down again`() {
        val r = rate(15 to 20, 15 to 30, 30 to 30)
        assertFalse("one dark picture", r.update(10.0, 50 * ms))
        assertFalse(r.update(10.5, 50 * ms))
        assertTrue("dark for a second", r.update(11.1, 50 * ms))
        assertEquals(Rate(30, 30), r.rate)
        assertFalse(r.update(12.0, 33 * ms))
        for (i in 0..9) assertFalse("street lamp", r.update(20.0 + i, 10 * ms))
        assertTrue(r.update(30.1, 10 * ms))
        assertEquals(Rate(15, 20), r.rate)
    }

    @Test fun `a phone with one rate never reports a change`() {
        val r = rate(30 to 30)
        for (i in 0..50) assertFalse(r.update(i * 0.5, 50 * ms))
    }

    @Test fun `only the highest tier takes thirty pictures per second`() {
        fun taken(tier: Int, gap: Int, offRoad: Boolean = false): Int { val p = PicturePace(); p.tier = tier; p.offRoad = offRoad; return (0 until 200).count { p.take(1000 * s + it * gap * ms + (it % 3) * ms) } }
        assertEquals(listOf(200, 200, 200), (0..2).map { taken(it, 50) })
        assertEquals(listOf(100, 100, 200), (0..2).map { taken(it, 33) })
        assertEquals("off the road 15 to 20 per second in every tier", listOf(100, 100, 100), (0..2).map { taken(it, 33, offRoad = true) })
        assertEquals(listOf(200, 200, 200), (0..2).map { taken(it, 50, offRoad = true) })
    }

    @Test fun `the main camera is found among wide and tele lenses`() {
        assertEquals(1, CameraChoice.main(listOf(108f, 68f, 24f)))
        assertEquals(0, CameraChoice.main(listOf(71f, 110f)))
        assertEquals("nothing fits: the system's first", 0, CameraChoice.main(listOf(null, 120f)))
    }

    @Test fun `picture sizes in order of preference`() {
        val sizes = listOf(640 to 480, 1920 to 1080, 1280 to 960, 1280 to 720, 1440 to 1080, 1088 to 1088, 4000 to 3000)
        val ranked = CameraChoice.rank(sizes, { it.first }, { it.second })
        assertEquals(listOf(1280 to 960, 1440 to 1080, 1280 to 720), ranked.take(3))
        assertEquals("without 4:3 the 16:9 one", 1280 to 720, CameraChoice.rank(sizes.filter { it.first * 3 != it.second * 4 }, { it.first }, { it.second }).first())
        assertEquals(sizes.toSet(), ranked.toSet())
    }

    @Test fun `a camera in use by another app comes back without retries`() {
        val w = CameraWatch()
        w.opened(100.0); w.picture(101.0)
        assertNull(w.problem)
        w.taken()
        assertEquals(Problem.CAMERA_BUSY, w.problem)
        for (t in 102..119) assertFalse("$t", w.retry(t.toDouble()))
        w.picture(120.0)
        assertNull(w.problem)
    }

    @Test fun `errors are retried with growing pauses`() {
        val w = CameraWatch()
        w.opened(0.0); w.failed(0.0)
        assertEquals(Problem.CAMERA_FAILED, w.problem)
        val tries = mutableListOf<Int>()
        for (t in 1..100) if (w.retry(t.toDouble())) { tries += t; w.opened(t.toDouble()); w.failed(t.toDouble()) }
        assertEquals(listOf(2, 6, 14, 30, 60, 90), tries)
        w.picture(100.0)
        assertNull(w.problem)
    }

    @Test fun `a silent camera is noticed`() {
        val w = CameraWatch()
        w.opened(0.0); w.picture(10.0)
        assertFalse(w.retry(13.0))
        assertFalse(w.retry(14.5))
        assertEquals(Problem.CAMERA_FAILED, w.problem)
        assertTrue(w.retry(16.6))
    }
}
