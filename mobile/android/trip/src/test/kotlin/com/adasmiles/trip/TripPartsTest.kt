package com.adasmiles.trip

import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.Reading
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class TripPartsTest {
    private val dt = 0.1

    /** Speeds from accelerations, ten readings per second. */
    private fun HardEvents.drive(start: Double, along: List<Double>, lateral: Double = 0.0) = along.fold(start) { v, a ->
        (v + a * dt).also { add(Reading(0.0, acceleration = a.toFloat(), lateral = lateral.toFloat()), it, dt) }
    }

    private fun seconds(s: Double, a: Double) = List((s / dt).toInt()) { a }

    @Test fun `one hard brake counts once`() {
        val e = HardEvents()
        e.drive(20.0, seconds(2.0, 0.0) + seconds(2.5, -5.0) + seconds(3.0, 0.0))
        assertEquals(listOf(1, 0, 0), listOf(e.brakes, e.starts, e.corners))
    }

    @Test fun `two brakes with a pause count twice, a stuttering one once`() {
        val e = HardEvents()
        e.drive(30.0, seconds(1.0, -5.0) + seconds(4.0, 0.0) + seconds(1.0, -5.0) + seconds(4.0, 0.0))
        assertEquals(2, e.brakes)
        val f = HardEvents()
        f.drive(30.0, seconds(1.0, -5.0) + seconds(0.5, 0.0) + seconds(1.0, -5.0) + seconds(0.5, 0.0) + seconds(1.0, -5.0))
        assertEquals(1, f.brakes)
    }

    @Test fun `ordinary braking, one wild value and a slipping phone do not count`() {
        val e = HardEvents()
        e.drive(20.0, seconds(5.0, -2.5) + listOf(-9.0, 0.0, 9.0, 0.0))
        repeat(20) { e.add(Reading(0.0, acceleration = -6f), 20.0, dt) }   // strong shaking, same speed
        repeat(20) { e.add(Reading(0.0, acceleration = Float.NaN, lateral = 80f), 20.0, dt) }
        assertEquals(listOf(0, 0, 0), listOf(e.brakes, e.starts, e.corners))
    }

    @Test fun `speed from before a gap does not explain an event after it`() {
        val e = HardEvents()
        e.drive(30.0, seconds(2.0, 0.0))
        e.reset()
        repeat(20) { e.add(Reading(0.0, acceleration = -6f), 20.0, dt) }   // shaking at a steady speed
        assertEquals(0, e.brakes)
    }

    @Test fun `hard start and corner`() {
        val e = HardEvents()
        e.drive(0.0, seconds(2.0, 3.5))
        assertEquals(1, e.starts)
        repeat(10) { e.add(Reading(0.0, lateral = -5f), 15.0, dt) }
        assertEquals(1, e.corners)
        val parked = HardEvents()
        repeat(30) { parked.add(Reading(0.0, lateral = 5f), 0.0, dt) }
        assertEquals("a phone in the hand of a standing driver", 0, parked.corners)
    }

    private fun FollowingMeter.follow(seconds: Int, gap: Float?, speed: Double = 25.0, reliable: Boolean = true) =
        repeat(seconds * 10) { add(Reading(0.0, headway = gap, leadReliable = reliable), speed, dt) }

    @Test fun `too close only when it lasts`() {
        val f = FollowingMeter()
        repeat(5) { f.follow(2, 0.6f); f.follow(5, 2f) }
        assertEquals(0.0, f.close, 0.0)
        assertEquals(35.0, f.all, 1e-6)
        f.follow(13, 0.6f)
        assertEquals(10.0, f.close, 0.11)
    }

    @Test fun `unreliable, slow, far and nonsense gaps do not count`() {
        val f = FollowingMeter()
        f.follow(20, 0.6f, reliable = false)
        f.follow(20, 0.6f, speed = 5.0)
        for (gap in listOf(8f, null, -1f, 0f, Float.NaN, Float.POSITIVE_INFINITY)) f.follow(20, gap)
        assertEquals(0.0, f.all, 0.0)
        assertEquals(0.0, f.close, 0.0)
    }

    private fun MotorwayMeter.go(seconds: Int, kmh: Double, limit: Limit = Limit.Unknown) = repeat(seconds) { add(limit, kmh / 3.6, kmh / 3.6, 1.0) }

    @Test fun `motorway by time or by sign`() {
        val overtaking = MotorwayMeter().apply { go(170, 100.0); go(5, 70.0); go(170, 100.0) }
        assertEquals("country road", 0.0, overtaking.metres, 0.0)
        val unknown = MotorwayMeter().apply { go(200, 108.0) }
        assertEquals("counts from the beginning", 6000.0, unknown.metres, 1e-6)
        for (sign in listOf(Limit.None, Limit.Kmh(120, false), Limit.Kmh(130, false))) assertEquals(300.0, MotorwayMeter().apply { go(10, 108.0, sign) }.metres, 1e-6)
        assertEquals(0.0, MotorwayMeter().apply { go(10, 108.0, Limit.Kmh(100, false)) }.metres, 0.0)
        assertEquals("a jam is not fast", 0.0, MotorwayMeter().apply { go(100, 30.0, Limit.None) }.metres, 0.0)
    }

    @Test fun `climb adds hills, not noise`() {
        val hills = Climb()
        repeat(3) { repeat(100) { hills.add(0.5) }; repeat(100) { hills.add(-0.5) } }
        assertEquals(150.0, hills.metres, 6.1)
        val flat = Climb()
        repeat(10_000) { flat.add(if (it % 2 == 0) 0.4 else -0.4) }
        assertEquals(0.0, flat.metres, 0.0)
        val down = Climb()
        repeat(1000) { down.add(-0.5) }
        assertEquals(0.0, down.metres, 0.0)
    }

    @Test fun `points keep sums and limits and stay few`() {
        val log = PointLog()
        fun reading(i: Int) = Reading(i.toDouble(), limit = if (i < 5000) Limit.Kmh(50, false) else Limit.None, altitude = i.toFloat())
        log.begin(reading(0))
        for (i in 1..10_000) log.add(i.toDouble(), 10.0, 1.0, 0.0005, reading(i))
        assertTrue(log.reduced(Int.MAX_VALUE).size <= 1201)
        for (max in listOf(1, 2, 7, 100, 600)) {
            val p = log.reduced(max)
            assertTrue("$max gives ${p.size}", p.size <= max)
            assertEquals(100_000f, p.last().distanceM, 0.1f)
            assertEquals(10_000f, p.last().t, 0f)
        }
        val p = log.reduced(600)
        assertTrue(p.size > 250)
        assertEquals(0f, p.first().t, 0f)
        assertEquals(0f, p.first().distanceM, 0f)
        assertTrue(p.zipWithNext().all { (a, b) -> a.t < b.t && a.distanceM < b.distanceM })
        assertTrue(p.drop(1).all { it.speed in 9.99f..10.01f && it.energyPer100Km!! in 4.99f..5.01f })
        assertEquals(50, p[10].limitKmh)
        assertEquals(PointLog.NO_LIMIT, p.last().limitKmh)
        assertEquals(10_000f, p.last().altitude)
        assertTrue(log.reduced(0).isEmpty() && log.reduced(-1).isEmpty() && PointLog().reduced(10).isEmpty())
    }

    @Test fun `no use per 100 km at walking pace`() {
        val log = PointLog()
        log.begin(Reading(0.0))
        log.add(1.0, 1.0, 1.0, 0.001, Reading(1.0))
        assertNull(log.reduced(10).last().energyPer100Km)
        assertEquals(0, log.reduced(10).last().limitKmh)
    }
}
