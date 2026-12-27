package com.adasmiles.trip

import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class BreakWatchTest {
    /** Drives on and returns the minutes at which a reminder came, counted from the start of this call. */
    private fun BreakWatch.go(minutes: Int, moving: Boolean? = true, hour: Int = 14) =
        (1..minutes * 60).filter { update(1.0, moving, hour) }.map { Math.round(it / 60.0).toInt() }

    @Test fun `by day after two hours, then every half hour`() = assertEquals(listOf(120, 150, 180), BreakWatch().go(185))

    @Test fun `at night after one and a half`() = assertEquals(listOf(90, 120), BreakWatch().go(125, hour = 2))

    @Test fun `traffic lights and jams are no rest, a quarter of an hour is`() {
        val w = BreakWatch()
        repeat(11) { w.go(9); w.go(1, moving = false) }
        assertEquals(listOf(10), w.go(12))
        assertEquals(emptyList<Int>(), w.go(16, moving = false))
        assertEquals(listOf(120), w.go(121))
    }

    @Test fun `no reminder while standing, it comes when the drive goes on`() {
        val w = BreakWatch()
        w.go(119)
        assertEquals(emptyList<Int>(), w.go(5, moving = false))
        assertTrue(w.update(1.0, true, 14))
    }

    @Test fun `unknown speed neither rests nor reminds`() {
        val w = BreakWatch()
        assertEquals(emptyList<Int>(), w.go(130, moving = null))
        assertTrue(w.update(1.0, true, 14))
    }

    @Test fun `nonsense steps change nothing`() {
        val w = BreakWatch()
        for (dt in listOf(0.0, -5.0, Double.NaN)) assertEquals(false, w.update(dt, true, 14))
        assertEquals(0.0, w.atWheelS, 0.0)
    }

    private fun trip(from: Int, to: Int, demo: Boolean = false) =
        TripRecord(carId = 1, startMillis = from * 60_000L, endMillis = to * 60_000L, zoneId = "UTC", totals = TripTotals(), demo = demo)

    @Test fun `short stops between trips do not reset the count`() {
        // 0-30, rest of 60 minutes, 90-150, 5 minutes for bread, 155-200, 10 minutes, now.
        val trips = listOf(trip(155, 200), trip(0, 30), trip(90, 150), trip(60, 80, demo = true))
        assertEquals((210 - 90) * 60.0, BreakWatch.carried(trips, 210 * 60_000L), 1e-9)
        assertEquals(0.0, BreakWatch.carried(trips, 216 * 60_000L), 0.0)
        assertEquals(0.0, BreakWatch.carried(emptyList(), 5), 0.0)
        assertTrue(BreakWatch(BreakWatch.carried(trips, 210 * 60_000L)).update(1.0, true, 14))
    }

    @Test fun `overlapping or broken records end the count instead of doubling it`() {
        assertEquals(20 * 60.0, BreakWatch.carried(listOf(trip(80, 95), trip(70, 90)), 100 * 60_000L), 1e-9)
        assertEquals(0.0, BreakWatch.carried(listOf(trip(99, 95)), 100 * 60_000L), 0.0)
    }
}
