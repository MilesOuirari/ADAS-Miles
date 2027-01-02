package com.adasmiles.drive.heat

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HeatGuardTest {
    private class Run(start: Int = 1) {
        val guard = HeatGuard(start)
        var t = 1000.0
        fun hold(h: Heat, seconds: Int, saving: Boolean = false): HeatPlan { repeat(seconds) { t += 1; guard.update(t, h, saving) }; return guard.plan }
    }

    private val cool = Heat(status = 0, headroom = 0.5f, batteryC = 30f, latencyMs = 40f)

    @Test fun `a cool phone gets full power after a minute`() {
        val r = Run()
        assertEquals(1, r.hold(cool, 59).tier)
        assertEquals(2, r.hold(cool, 3).tier)
    }

    @Test fun `every source of heat lowers the tier at once`() {
        for ((heat, tier) in listOf(
            cool.copy(status = 1) to 1, cool.copy(status = 2) to 0,
            cool.copy(headroom = 0.87f) to 1, cool.copy(headroom = 0.96f) to 0,
            cool.copy(batteryC = 43f) to 1, cool.copy(batteryC = 47f) to 0,
        )) {
            val r = Run(2)
            assertEquals("$heat", tier, r.hold(heat, 1).tier)
            assertTrue(r.guard.plan.camera)
        }
    }

    @Test fun `hot is the phone alone, not a slow one or a wish`() {
        val r = Run(2)
        r.hold(cool.copy(latencyMs = 900f), 600)
        assertEquals(0, r.guard.plan.tier)
        assertFalse("slow", r.guard.hot)
        r.hold(cool, 300, saving = true)
        assertFalse("saving", r.guard.hot)
        for (saving in listOf(true, false)) for (heat in listOf(cool.copy(status = 2), cool.copy(batteryC = 47f), cool.copy(headroom = 0.96f), cool.copy(status = 3))) {
            val g = Run(2)
            g.hold(cool, 5, saving)
            assertFalse(g.guard.hot)
            g.hold(heat, 1, saving)
            assertTrue("$heat, saving $saving", g.guard.hot)
            g.hold(cool, 30, saving)
            assertTrue("not at once again", g.guard.hot)
            g.hold(cool, 32, saving)
            assertFalse(g.guard.hot)
        }
        val edge = Run(2)
        edge.hold(cool.copy(batteryC = 46.5f), 1)
        edge.hold(cool.copy(batteryC = 45f), 600)
        assertTrue("without any reserve it would swing", edge.guard.hot)
    }

    @Test fun `severe heat rests the camera and only real cooling wakes it`() {
        val r = Run(2)
        assertEquals(HeatPlan(0, 0, camera = false), r.hold(cool.copy(status = 3), 1))
        assertFalse("still moderate: may come back only after a long rest", r.hold(cool.copy(status = 2), 100).camera)
        assertTrue(r.hold(cool.copy(status = 2), 30).camera)
        assertEquals("not straight to full power", 0, r.guard.plan.tier)
        for (status in 4..6) assertFalse("$status", Run().hold(Heat(status = status), 1).camera)
        assertFalse("battery alone, for Android 8 and 9", Run().hold(Heat(batteryC = 51f), 1).camera)
    }

    @Test fun `no swinging around a threshold`() {
        val r = Run(2)
        r.hold(cool.copy(batteryC = 42.2f), 1)
        var changes = 0
        var last = r.guard.plan.tier
        repeat(1800) {
            r.hold(cool.copy(batteryC = if (it % 40 < 20) 41.6f else 42.3f), 1)
            if (r.guard.plan.tier != last) { changes++; last = r.guard.plan.tier }
        }
        assertEquals(0, changes)
        assertEquals(2, r.hold(cool.copy(batteryC = 39.5f), 61).tier)
    }

    @Test fun `a slow phone steps down and tries again more and more rarely`() {
        val r = Run(2)
        var downs = 0
        val tries = mutableListOf<Double>()
        var last = 2
        repeat(7200) {
            // Too slow for full power, fine one step below.
            r.hold(cool.copy(latencyMs = if (r.guard.plan.tier == 2) 170f else 80f), 1)
            val now = r.guard.plan.tier
            if (now < last) downs++
            if (now > last) tries += r.t
            last = now
        }
        assertTrue("tried $tries", tries.size in 3..8)
        assertEquals(downs, tries.size + 1)
        val gaps = tries.zipWithNext { a, b -> b - a }
        assertTrue("$gaps", gaps.zipWithNext().all { (a, b) -> b >= a })
        assertTrue(r.guard.plan.camera)
    }

    @Test fun `the street around steps back before everything that warns`() {
        for ((heat, tier, street) in listOf(
            Triple(cool.copy(headroom = 0.81f), 2, 1), Triple(cool.copy(headroom = 0.91f), 1, 0),
            Triple(cool.copy(batteryC = 40.5f), 2, 1), Triple(cool.copy(batteryC = 44.5f), 1, 0),
        )) {
            val r = Run(2)
            assertEquals("$heat", HeatPlan(tier, street, true), r.hold(heat, 1))
            assertEquals("stays", HeatPlan(tier, street, true), r.hold(heat, 200))
            assertEquals("and comes back last", 2, r.hold(cool, 61 * 3).street)
        }
    }

    @Test fun `on a slow phone only the street around rests if that is enough`() {
        val r = Run(2)
        var least = 2
        repeat(3600) {
            r.hold(cool.copy(latencyMs = if (r.guard.plan.street == 2) 170f else 80f), 1)
            least = minOf(least, r.guard.plan.tier)
        }
        assertEquals("warnings go on with full power", 2, least)
        assertEquals(1, r.guard.plan.street)
    }

    @Test fun `short slow moments do not matter`() {
        val r = Run(2)
        repeat(100) { r.hold(cool.copy(latencyMs = 300f), 3); r.hold(cool, 2) }
        assertEquals(2, r.guard.plan.tier)
    }

    @Test fun `slowness never switches the camera off`() {
        val r = Run(0)
        assertEquals(HeatPlan(0, 0, true), r.hold(cool.copy(latencyMs = 900f, status = 2), 600))
    }

    @Test fun `saving power means the lowest tier`() {
        val r = Run(2)
        assertEquals(HeatPlan(0, 0, true), r.hold(cool, 200, saving = true))
        assertEquals(1, r.hold(cool, 62).tier)
    }

    @Test fun `phones that tell nothing work normally`() {
        val r = Run()
        assertEquals(HeatPlan(2, 2, true), r.hold(Heat(), 61))
        assertEquals("broken values are ignored", HeatPlan(2, 2, true), r.hold(Heat(headroom = Float.NaN, batteryC = 2000f, latencyMs = Float.NaN), 60))
    }
}
