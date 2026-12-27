package com.adasmiles.trip

import com.adasmiles.contracts.*
import com.adasmiles.contracts.TipKind.*
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class CoachTest {
    private val car = CarProfile(id = 1, pricePerUnit = 1.80)
    private val good = TripTotals(distanceM = 40_000.0, drivingS = 2400.0, energy = 2.6, followingS = 900.0, limitKnownS = 1500.0, maxSpeed = 30.0)
    private fun record(t: TripTotals, id: Long = 100) = TripRecord(id, 1, id * 1000, id * 1000 + 500, "UTC", t)
    private fun tips(t: TripTotals, earlier: List<TripTotals> = emptyList(), profile: CarProfile = car) = Coach.tips(record(t), profile, earlier.mapIndexed { i, e -> record(e, i + 1L) })

    @Test fun `too little is no score`() {
        for (t in listOf(TripTotals(), good.copy(distanceM = 2900.0), good.copy(drivingS = 200.0), good.copy(coverage = 0.6), good.copy(energy = 0.0, followingS = 0.0, limitKnownS = 0.0))) {
            assertNull(Coach.score(t))
            assertTrue(tips(t).isEmpty())
        }
    }

    @Test fun `faultless drive`() {
        assertEquals(DriveScore(100, 100, 100, 100, 100), Coach.score(good))
        assertEquals(listOf(Tip(WELL_DONE, 100.0)), tips(good))
    }

    @Test fun `unknown parts stay empty and do not pull down`() {
        val s = Coach.score(good.copy(followingS = 60.0, closeFollowingS = 60.0, limitKnownS = 0.0))!!
        assertEquals(DriveScore(100, DriveScore.UNKNOWN, 100, DriveScore.UNKNOWN, 100), s)
        assertTrue("no praise for something that nobody saw", tips(good.copy(followingS = 0.0, limitKnownS = 0.0)).isEmpty())
    }

    @Test fun `every fault lowers its own part only`() {
        val all = listOf(
            good.copy(closeFollowingS = 300.0) to { s: DriveScore -> s.distance }, good.copy(hardBrakes = 10) to { s: DriveScore -> s.smooth },
            good.copy(speedingS = 450.0) to { s: DriveScore -> s.limits }, good.copy(avoidable = mapOf(LOWER_TOP_SPEED to 0.3)) to { s: DriveScore -> s.economy },
        )
        for ((t, part) in all) {
            val s = Coach.score(t)!!
            assertTrue("$s", part(s) in 0..65 && s.total in 50..95)
            assertEquals("$s", 1, listOf(s.distance, s.smooth, s.limits, s.economy).count { it < 100 })
        }
        val worst = Coach.score(good.copy(closeFollowingS = 900.0, hardBrakes = 90, speedingS = 1500.0, avoidable = mapOf(LOWER_TOP_SPEED to 9.0)))
        assertEquals(DriveScore(0, 0, 0, 0, 0), worst)
    }

    @Test fun `one brake on a short trip is no disaster`() {
        assertTrue(Coach.score(good.copy(distanceM = 3500.0, drivingS = 400.0, hardBrakes = 1))!!.smooth >= 80)
        assertTrue("no tip for a single event", tips(good.copy(hardBrakes = 1)).none { it.kind == BRAKE_EARLIER })
    }

    @Test fun `safety first, three tips at most`() {
        val t = tips(good.copy(closeFollowingS = 450.0, speedingS = 750.0, hardBrakes = 12, hardStarts = 12, hardCorners = 12, avoidable = mapOf(LOWER_TOP_SPEED to 0.5, SWITCH_OFF_ENGINE to 0.4)))
        assertEquals(3, t.size)
        assertEquals(setOf(KEEP_DISTANCE, WATCH_LIMIT), t.take(2).map { it.kind }.toSet())
        assertEquals(50.0, t.first { it.kind == KEEP_DISTANCE }.value, 1e-9)
        assertEquals(12.5, t.first { it.kind == WATCH_LIMIT }.value, 1e-9)
    }

    @Test fun `savings in money per 100 km`() {
        val tip = tips(good.copy(followingS = 0.0, limitKnownS = 0.0, avoidable = mapOf(LOWER_TOP_SPEED to 0.4))).single { it.kind == LOWER_TOP_SPEED }
        assertEquals(0.4 * 1.80 / 0.4, tip.saving!!, 1e-9)
        assertEquals(30.0, tip.value, 0.0)
        assertTrue("a few cents are not worth a word", tips(good.copy(avoidable = mapOf(LOWER_TOP_SPEED to 0.02))).none { it.kind == LOWER_TOP_SPEED })
    }

    @Test fun `no tip to switch off an engine that is off anyway`() {
        val waiting = good.copy(avoidable = mapOf(SWITCH_OFF_ENGINE to 0.4), standingS = 900.0)
        assertEquals(15.0, tips(waiting).single { it.kind == SWITCH_OFF_ENGINE }.value, 0.0)
        for (e in listOf(Energy.ELECTRIC, Energy.HYBRID)) assertTrue(tips(waiting, profile = car.copy(energy = e)).none { it.kind == SWITCH_OFF_ENGINE })
    }

    @Test fun `a habit gets a tip, chance does not`() {
        val once = good.copy(hardCorners = 1)
        assertTrue(tips(once, List(5) { good }).none { it.kind == SLOW_IN_CORNERS })
        assertTrue(tips(once, List(5) { once }).any { it.kind == SLOW_IN_CORNERS })
    }

    @Test fun `praise for getting better`() {
        val bad = good.copy(closeFollowingS = 250.0, speedingS = 400.0, hardBrakes = 8)
        val better = good.copy(closeFollowingS = 100.0, speedingS = 150.0)
        assertTrue("${Coach.score(bad)} ${Coach.score(better)}", Coach.score(better)!!.total in 70..89)
        assertEquals(WELL_DONE, tips(better, List(4) { bad }).first().kind)
        assertTrue(tips(better, List(4) { good }).none { it.kind == WELL_DONE })
    }

    @Test fun `later trips, other cars and demos do not count as experience`() {
        val once = good.copy(hardCorners = 1)
        val others = List(5) { record(once, 200L + it) } + List(5) { record(once, 1L + it).copy(carId = 2) } + List(5) { record(once, 1L + it).copy(demo = true) }
        assertTrue(Coach.tips(record(once), car, others).none { it.kind == SLOW_IN_CORNERS })
    }

    @Test fun `score follows a real drive`() {
        val golf = car.copy(energy = Energy.PETROL)
        fun drive(speed: Double, gap: Float) = TripMeter(golf).apply {
            for (i in 0..1200) add(Reading(i.toDouble(), speed = speed.toFloat(), headway = gap, leadReliable = true, limit = Limit.Kmh(120, false)), i * 1000L)
        }.totals
        val calm = Coach.score(drive(31.0, 2.2f))!!
        val pushing = Coach.score(drive(42.0, 0.6f))!!
        assertEquals(100, calm.total)
        assertTrue("$pushing", pushing.total < 35 && pushing.distance == 0 && pushing.limits == 0 && pushing.economy < 40)
        assertTrue(drive(42.0, 0.6f).avoidable.getValue(LOWER_TOP_SPEED) > 0)
    }
}
