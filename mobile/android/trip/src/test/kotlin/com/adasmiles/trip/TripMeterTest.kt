package com.adasmiles.trip

import com.adasmiles.contracts.*
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.Instant
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin
import kotlin.random.Random

class TripMeterTest {
    private val golf = CarProfile(energy = Energy.PETROL, massKg = 1380.0, dragAreaM2 = 0.61, powerKw = 96.0, displacementL = 1.5, pricePerUnit = 1.80)
    private val electric = CarProfile(energy = Energy.ELECTRIC, massKg = 1880.0, dragAreaM2 = 0.63, powerKw = 150.0, displacementL = 0.0, pricePerUnit = 0.40)
    private val noon = Instant.parse("2026-06-10T10:00:00Z").toEpochMilli()

    private fun TripMeter.feed(readings: List<Reading>, start: Long = noon) = apply { readings.forEach { add(it, start + (it.time * 1000).toLong()) } }

    /** Town and country for ten minutes: speeds between 0 and 25 m/s with halts. */
    private fun speedAt(t: Double) = (12.5 - 14 * cos(2 * PI * t / 120)).coerceIn(0.0, 25.0)
    private fun mixed(hz: Double, seconds: Int = 600, change: (Reading) -> Reading = { it }) =
        (0..(seconds * hz).toInt()).map { i -> change(Reading(time = i / hz, speed = speedAt(i / hz).toFloat(), slope = 0f)) }

    private fun even(seconds: Int, speed: Double, hz: Int = 1, from: Double = 0.0, change: (Reading) -> Reading = { it }) =
        (0..seconds * hz).map { change(Reading(time = from + it.toDouble() / hz, speed = speed.toFloat())) }

    // Sums

    @Test fun `ten minutes at 100`() {
        val t = TripMeter(golf).feed(even(600, 27.78)).totals
        assertEquals(16_668.0, t.distanceM, 1.0)
        assertEquals(600.0, t.drivingS, 1e-6)
        assertEquals(0.0, t.standingS, 0.0)
        assertEquals(27.78, t.maxSpeed, 0.01)
        assertEquals(1.0, t.coverage, 0.0)
        assertTrue("${t.per100Km}", t.per100Km!! in 5.0..7.0)
        assertEquals(t.energy * 1.80, t.cost, 1e-9)
        assertEquals(t.energy * 2.37, t.co2Kg, 1e-9)
        assertEquals(1.0, t.learnedFactor!!, 0.0)
    }

    @Test fun `rate of the readings does not matter`() {
        val reference = TripMeter(golf).feed(mixed(1.0)).totals
        for (hz in listOf(2.0, 5.0, 10.0, 15.0, 20.0)) {
            val t = TripMeter(golf).feed(mixed(hz)).totals
            assertEquals("$hz Hz", reference.distanceM, t.distanceM, 0.01 * reference.distanceM)
            assertEquals("$hz Hz", reference.energy, t.energy, 0.02 * reference.energy)
            assertEquals("$hz Hz", 600.0, t.drivingS + t.standingS, 1e-6)
            assertEquals("$hz Hz", reference.standingS, t.standingS, 8.0)
        }
        val random = Random(4)
        val times = generateSequence(0.0) { it + random.nextDouble(0.05, 1.0) }.takeWhile { it < 600 }.toList()
        val uneven = TripMeter(golf).feed(times.map { Reading(it, speed = speedAt(it).toFloat(), slope = 0f) }).totals
        assertEquals(reference.energy, uneven.energy, 0.03 * reference.energy)
    }

    @Test fun `standing still needs fuel but no road`() {
        val random = Random(1)
        val t = TripMeter(golf).feed(even(600, 0.0, 10) { it.copy(speed = random.nextDouble(0.0, 0.7).toFloat()) }).totals
        assertEquals("noise of a parked car", 0.0, t.distanceM, 0.0)
        assertEquals(600.0, t.standingS, 1e-6)
        assertTrue("${t.idleEnergy}", t.idleEnergy in 0.05..0.2 && t.idleEnergy <= t.energy)
        assertNull(t.per100Km)
    }

    @Test fun `hills cost fuel and count as climb`() {
        val flat = TripMeter(golf).feed(even(600, 20.0) { it.copy(slope = 0f) }).totals
        val up = TripMeter(golf).feed(even(600, 20.0) { it.copy(slope = 0.05f) }).totals
        assertEquals(600.0, up.climbM, 5.0)
        assertEquals(0.0, flat.climbM, 0.0)
        assertTrue(up.energy > 1.6 * flat.energy)
        assertEquals("unknown slope counts as flat", flat.energy, TripMeter(golf).feed(even(600, 20.0)).totals.energy, 1e-9)
    }

    @Test fun `electric car gains downhill, totals never fall below zero`() {
        val t = TripMeter(electric).feed(even(300, 15.0) { it.copy(slope = -0.08f) }).totals
        assertEquals(0.0, t.energy, 0.0)
        assertEquals(0.0, t.cost, 0.0)
        assertTrue(t.idleEnergy in 0.0..t.energy)
        val upAndDown = TripMeter(electric).feed(even(600, 15.0) { it.copy(slope = if (it.time < 300) 0.05f else -0.05f) }).totals
        val flat = TripMeter(electric).feed(even(600, 15.0)).totals
        assertTrue("some of the climb is lost", upAndDown.energy > 1.05 * flat.energy)
    }

    @Test fun `cold engine needs more than a warm one`() {
        val cold = TripMeter(golf).feed(even(600, 20.0)).totals.energy
        val warm = TripMeter(golf, restHours = 0.1).feed(even(600, 20.0)).totals.energy
        assertTrue("${cold - warm}", cold - warm in 0.01..0.06)
    }

    @Test fun `season changes the use`() {
        val here = { r: Reading -> r.copy(latitude = 51.0, longitude = 10.0, gpsOk = true) }
        val summer = TripMeter(electric).feed(even(600, 20.0, change = here)).totals.energy
        val winter = TripMeter(electric).feed(even(600, 20.0, change = here), Instant.parse("2026-01-15T10:00:00Z").toEpochMilli()).totals.energy
        assertTrue("${winter / summer}", winter / summer in 1.1..1.6)
    }

    // Gaps, unknown values, jumping clocks

    @Test fun `short gaps are bridged`() {
        val t = TripMeter(golf).feed(even(600, 20.0).filter { it.time % 60 !in 10.0..17.0 }).totals
        assertEquals(12_000.0, t.distanceM, 1.0)
        assertEquals(1.0, t.coverage, 0.0)
    }

    /** 20 m/s to the east at 50 degrees north. */
    private fun east(r: Reading) = r.copy(latitude = 50.0, longitude = 8.0 + r.time * 20 / (6_371_000 * cos(Math.toRadians(50.0))) * 180 / PI, gpsOk = true)

    @Test fun `tunnel - distance between both ends counts, but lowers the coverage`() {
        val withPlaces = TripMeter(golf).feed(even(600, 20.0, change = ::east).map { if (it.time in 200.0..299.0) it.copy(speed = null, latitude = null, longitude = null, gpsOk = false) else it }).totals
        assertEquals(12_000.0, withPlaces.distanceM, 60.0)
        assertEquals(1 - 101.0 / 600, withPlaces.coverage, 0.01)
        assertEquals(600.0, withPlaces.drivingS, 1e-6)
        val complete = TripMeter(golf).feed(even(600, 20.0, change = ::east)).totals
        assertEquals(complete.energy, withPlaces.energy, 0.03 * complete.energy)
        val speedsOnly = TripMeter(golf).feed(even(600, 20.0).filter { it.time !in 200.0..299.0 }).totals
        assertEquals(12_000.0, speedsOnly.distanceM, 60.0)
    }

    @Test fun `half an hour without places is not invented`() {
        val t = TripMeter(golf).feed(even(100, 20.0) + even(100, 20.0, from = 1900.0)).totals
        assertEquals(4000.0, t.distanceM, 1.0)
        assertEquals(2000.0, t.drivingS + t.standingS, 1e-6)
    }

    @Test fun `parked during a gap`() {
        val t = TripMeter(golf).feed((even(100, 20.0) + even(100, 20.0, from = 700.0)).map { r -> r.copy(latitude = 50.0, longitude = 8.0, gpsOk = true) }).totals
        assertEquals(4000.0, t.distanceM, 1.0)
        assertEquals(1.0, t.coverage, 0.0)
        assertEquals(600.0, t.standingS, 1.0)
    }

    @Test fun `an impossible jump of the place adds nothing`() {
        val t = TripMeter(golf).feed(even(100, 20.0) { it.copy(latitude = 50.0, longitude = 8.0, gpsOk = true) } + even(100, 20.0, from = 160.0) { it.copy(latitude = 10.0, longitude = -80.0, gpsOk = true) }).totals
        assertEquals(4000.0, t.distanceM, 1.0)
    }

    @Test fun `repeated and late readings change nothing`() {
        val clean = TripMeter(golf).feed(mixed(10.0)).totals
        val dirty = TripMeter(golf).feed(mixed(10.0).flatMapIndexed { i, r -> if (i % 7 == 3) listOf(r, r, r.copy(time = r.time - 0.5, speed = 60f)) else listOf(r) }).totals
        assertEquals(clean, dirty)
    }

    @Test fun `clock of the readings jumps`() {
        val parts = listOf(even(300, 20.0), even(300, 20.0, from = 1_000_000.0), even(300, 20.0, from = 5.0))
        val meter = TripMeter(golf)
        var wall = noon
        for (r in parts.flatten()) { meter.add(r, wall); wall += 1000 }
        val t = meter.totals
        assertEquals("only the seconds of the two jumps are missing", 18_000.0, t.distanceM, 45.0)
        assertTrue(t.drivingS + t.standingS in 895.0..903.0)
        assertEquals(1.0, t.coverage, 0.01)
    }

    @Test fun `wall clock jumps`() {
        val meter = TripMeter(golf)
        even(600, 20.0).forEachIndexed { i, r -> meter.add(r, noon + i * 1000L + if (i > 300) -86_400_000L * 400 else 0) }
        assertEquals(12_000.0, meter.totals.distanceM, 1.0)
        assertTrue(meter.totals.energy < 1.0)
    }

    @Test fun `speed never known`() {
        val t = TripMeter(golf).feed(even(100, 0.0) { it.copy(speed = null) })
        assertEquals(0.0, t.totals.distanceM, 0.0)
        assertEquals(0.0, t.totals.energy, 0.0)
        assertNull(t.energyNow)
        assertEquals(1.0, t.totals.coverage, 0.0)
    }

    @Test fun `nothing recorded`() {
        val m = TripMeter(golf)
        assertEquals(0.0, m.totals.distanceM, 0.0)
        assertNull(m.energyNow)
        assertTrue(m.points().isEmpty())
    }

    @Test fun `one wild speed among good ones does little harm`() {
        val clean = TripMeter(golf).feed(even(600, 20.0)).totals
        for (wild in listOf(Float.NaN, Float.POSITIVE_INFINITY, -500f, 9999f, 89f, -3f, 0f)) {
            val t = TripMeter(golf).feed(even(600, 20.0).map { if (it.time == 300.0) it.copy(speed = wild) else it }).totals
            assertEquals("$wild", clean.distanceM, t.distanceM, 75.0)
            assertEquals("$wild", clean.energy, t.energy, 0.06 * clean.energy)
            assertEquals("$wild", 20.0, t.maxSpeed, 0.5)
        }
    }

    @Test fun `random garbage never gives negative, infinite or shrinking sums`() {
        val r = Random(11)
        fun f(): Float = when (r.nextInt(8)) { 0 -> Float.NaN; 1 -> Float.NEGATIVE_INFINITY; 2 -> 1e30f; 3 -> -r.nextFloat() * 100; else -> r.nextFloat() * 40 }
        for (car in listOf(golf, electric, golf.copy(energy = Energy.HYBRID), golf.copy(energy = Energy.DIESEL, massKg = Double.NaN, pricePerUnit = Double.NaN))) {
            val m = TripMeter(car)
            var time = 0.0
            var before = m.totals
            repeat(20_000) {
                time += when (r.nextInt(100)) { 0 -> -r.nextDouble(1e4); 1 -> r.nextDouble(1e4); 2 -> 0.0; 3 -> Double.NaN.takeIf { false } ?: 0.0; else -> r.nextDouble(1.0) }
                m.add(
                    Reading(
                        if (r.nextInt(200) == 0) Double.NaN else time, speed = f().takeIf { r.nextInt(5) > 0 }, acceleration = f(), lateral = f(), slope = f().takeIf { r.nextBoolean() },
                        gpsOk = r.nextBoolean(), latitude = f().toDouble(), longitude = f().toDouble(), altitude = f(), headway = f(), leadReliable = r.nextBoolean(), limit = Limit.Kmh(r.nextInt(-10, 200), r.nextBoolean()),
                    ),
                    if (r.nextInt(50) == 0) r.nextLong() else noon + (time * 1000).toLong(),
                )
                m.energyNow?.let { e -> assertTrue("$e", e in 0.0..99.9) }
                if (it % 100 == 0) {
                    val t = m.totals
                    for (x in listOf(t.distanceM, t.drivingS, t.standingS, t.energy, t.cost, t.co2Kg, t.idleEnergy, t.climbM, t.maxSpeed, t.speedingS, t.nightS, t.motorwayM, t.coverage) + t.avoidable.values) assertTrue("$t", x.isFinite() && x >= 0)
                    assertTrue(t.distanceM >= before.distanceM && t.drivingS >= before.drivingS && t.coverage <= 1 && t.maxSpeed < 90 && t.motorwayM <= t.distanceM + 1e-6)
                    before = t
                }
            }
            assertTrue(m.points().all { it.speed.isFinite() && it.distanceM.isFinite() })
        }
    }

    // Limits, alerts, night

    @Test fun `speeding counts only above limit and margin`() {
        fun speeding(kmh: Double, limit: Limit) = TripMeter(golf).feed(even(100, kmh / 3.6) { it.copy(limit = limit) }).totals.let { it.speedingS to it.limitKnownS }
        assertEquals(0.0 to 100.0, speeding(54.0, Limit.Kmh(50, false)))
        assertEquals(100.0 to 100.0, speeding(56.0, Limit.Kmh(50, false)))
        assertEquals("no limit", 0.0 to 100.0, speeding(200.0, Limit.None))
        assertEquals("unknown", 0.0 to 0.0, speeding(200.0, Limit.Unknown))
        assertEquals("only when wet", 0.0 to 0.0, speeding(120.0, Limit.Kmh(80, true)))
        assertEquals("misread sign", 0.0 to 0.0, speeding(120.0, Limit.Kmh(0, false)))
    }

    @Test fun `every alert counts once`() {
        fun alert(serial: Long, kind: AlertKind) = Alert.None.copy(kind = kind, serial = serial)
        val kinds = AlertKind.entries.filter { it != AlertKind.NONE }
        val t = TripMeter(golf).feed(even(100, 20.0, 10) { r ->
            r.copy(alert = when (r.time) { in 10.0..12.0 -> alert(1, kinds[0]); in 20.0..21.0 -> alert(2, kinds[1]); in 30.0..31.0 -> alert(3, kinds[0]); else -> Alert.None })
        }).totals
        assertEquals(mapOf(kinds[0] to 2, kinds[1] to 1), t.alerts)
    }

    @Test fun `night begins at sunset at the place`() {
        // Sunset in Berlin on 21 June 2024 is at 19:33 UTC.
        val start = Instant.parse("2024-06-21T19:03:00Z").toEpochMilli()
        val berlin = { r: Reading -> r.copy(latitude = 52.52, longitude = 13.405, gpsOk = true) }
        assertEquals(1800.0, TripMeter(golf).feed(even(3600, 20.0, change = berlin), start).totals.nightS, 180.0)
        assertEquals("place unknown", 0.0, TripMeter(golf).feed(even(600, 20.0), start + 7_200_000).totals.nightS, 0.0)
    }

    // Display

    @Test fun `present use is smooth and settles`() {
        val m = TripMeter(golf, restHours = 0.0)
        val shown = even(60, 27.78, 10).map { r -> m.add(r, noon); m.energyNow }
        assertNull(shown.first())
        val steady = EnergyModel(golf).apply { temperature = Sky.usualTemperature(noon) }.steady(27.78) / 27.78 * 100_000
        assertEquals(steady, shown.last()!!, 0.05 * steady)
        val known = shown.filterNotNull()
        assertTrue(known.zipWithNext().all { (a, b) -> kotlin.math.abs(a - b) < 1.0 })
        even(30, 27.78, 10, from = 60.1) { it.copy(slope = -0.08f) }.forEach { m.add(it, noon) }
        assertEquals("coasting", 0.0, m.energyNow!!, 0.05)
        even(30, 0.0, 10, from = 91.0).forEach { m.add(it, noon) }
        assertTrue("litres per hour at a standstill: ${m.energyNow}", m.energyNow!! in 0.4..1.2)
        m.add(Reading(130.0, speed = null), noon)
        assertNull("unknown speed", m.energyNow)
    }

    @Test fun `points follow the drive`() {
        val m = TripMeter(golf).feed(mixed(10.0) { it.copy(limit = Limit.Kmh(50, false), altitude = 100f + it.time.toFloat()) })
        val p = m.points(100)
        assertTrue("${p.size}", p.size in 50..100)
        assertEquals(m.totals.distanceM.toFloat(), p.last().distanceM, 30f)
        assertEquals(600f, p.last().t, 1.1f)
        assertEquals(0f, p.first().t, 0f)
        assertTrue(p.all { it.limitKmh == 50 && it.speed in 0f..25f })
        assertTrue(p.zipWithNext().all { (a, b) -> b.t > a.t && b.distanceM >= a.distanceM && b.altitude!! > a.altitude!! })
    }

    @Test fun `a day at the wheel stays small and fast`() {
        val m = TripMeter(golf)
        var millis = System.nanoTime()
        for (i in 0 until 10 * 3600 * 15) m.add(Reading(i / 15.0, speed = (15 + 10 * sin(i / 900.0)).toFloat(), slope = 0f), noon + i * 66L)
        millis = (System.nanoTime() - millis) / 1_000_000
        assertTrue("$millis ms for ten hours", millis < 5000)
        assertTrue(m.points(Int.MAX_VALUE).size <= 1201)
        assertEquals(540.0, m.totals.distanceM / 1000, 5.0)
    }

    @Test fun `calm drive has nothing to save, a rushed one has`() {
        val calm = TripMeter(golf).feed(even(600, 27.78)).totals
        assertFalse(calm.avoidable.values.any { it > 0.001 })
        val fast = TripMeter(golf).feed(even(600, 45.0)).totals
        val saved = fast.avoidable.getValue(TipKind.LOWER_TOP_SPEED)
        val slower = EnergyModel(golf).apply { temperature = Sky.usualTemperature(noon) }.let { it.steady(45.0) * 600 - it.steady(120 / 3.6) * 600 * 45 / (120 / 3.6) }
        assertEquals(slower, saved, 0.02 * slower)
        assertTrue(min(saved, fast.energy) == saved)
    }
}
