package com.adasmiles.trip

import com.adasmiles.contracts.*
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.Instant
import java.time.YearMonth
import java.time.ZoneId
import kotlin.random.Random

class FuelLearningTest {
    private val car = CarProfile(id = 1, pricePerUnit = 1.70)
    private val day = 86_400_000L
    private val start = Instant.parse("2026-01-31T12:00:00Z").toEpochMilli()

    /** 500 km between two fillings, expected 30 litres. */
    private fun trip(i: Int, expected: Double = 30.0, km: Double = 500.0, factor: Double? = 1.0) =
        TripRecord(i.toLong(), 1, start + i * 10 * day + day, start + i * 10 * day + 2 * day, "Europe/Berlin", TripTotals(distanceM = km * 1000, energy = expected, learnedFactor = factor))

    private fun fill(i: Int, litres: Double, odometer: Double? = 10_000 + i * 500.0, full: Boolean = true) = FillUp(i.toLong(), 1, start + i * 10 * day, litres, 1.80, full, odometer)

    /** Intervals of the given real use. */
    private fun learn(vararg litres: Double, trips: List<TripRecord> = litres.indices.map { trip(it) }) =
        FuelLearning.learn(car, listOf(fill(0, 40.0)) + litres.mapIndexed { i, l -> fill(i + 1, l) }, trips)

    @Test fun `learns the factor, carefully at first`() {
        assertEquals(1.0, learn(), 0.0)
        val one = learn(36.0)
        assertTrue("$one", one in 1.12..1.19)
        val six = learn(36.0, 36.0, 36.0, 36.0, 36.0, 36.0)
        assertTrue("$six", six in 1.18..1.20)
        assertEquals("exact model", 1.0, learn(30.0, 30.0), 1e-9)
    }

    @Test fun `trips recorded with an older factor teach the same`() {
        val raw = learn(36.0, 36.0)
        val scaled = learn(36.0, 36.0, trips = listOf(trip(0, 30.0 * 1.3, factor = 1.3), trip(1, 30.0 * 0.9, factor = 0.9)))
        assertEquals(raw, scaled, 1e-9)
    }

    @Test fun `one wrong entry among good ones is ignored`() {
        val good = learn(33.0, 33.5, 32.5, 33.0, 33.0)
        assertEquals("tank was not full: too little, then too much", good, learn(33.0, 20.0, 46.0, 33.5, 32.5, 33.0, 33.0), 0.012)
        assertEquals("one filling forgotten", good, learn(33.0, 33.5, 32.5, 33.0, 33.0, 50.0), 0.012)
        assertEquals("slipped decimal point", good, learn(33.0, 330.0, 33.5, 32.5, 33.0, 33.0), 0.012)
    }

    @Test fun `follows a change of the car`() {
        val before = learn(30.0, 30.0, 30.0, 30.0)
        val after = learn(30.0, 30.0, 30.0, 30.0, 33.0, 33.0, 33.0, 33.0)
        assertTrue("$before $after", after > before + 0.05)
    }

    @Test fun `noise of the pump averages out`() {
        val r = Random(2)
        val errors = List(200) { learn(*DoubleArray(8) { 34.5 * (1 + r.nextDouble(-0.08, 0.08)) }) / 1.15 - 1 }
        assertTrue(errors.all { kotlin.math.abs(it) < 0.06 })
        assertEquals(0.0, errors.average(), 0.01)
    }

    @Test fun `limits and implausible intervals`() {
        assertEquals(1.6, learn(54.0, 54.0, 54.0, 54.0, 54.0, 54.0, 54.0), 0.03)
        assertTrue(learn(*DoubleArray(12) { 56.9 }) <= 1.6)
        assertTrue(learn(*DoubleArray(12) { 15.1 }) >= 0.6)
        val known = car.copy(learnedFactor = 1.1)
        assertEquals("only nonsense: keep what is known", 1.1, FuelLearning.learn(known, listOf(fill(0, 40.0), fill(1, 400.0)), listOf(trip(0))), 0.0)
        assertEquals("fill-ups deleted: start anew", 1.0, FuelLearning.learn(known, emptyList(), listOf(trip(0))), 0.0)
    }

    @Test fun `kilometres without recording are added by the odometer`() {
        val i = FuelLearning.intervals(car, listOf(fill(0, 40.0), fill(1, 36.0)), listOf(trip(0, expected = 24.0, km = 400.0))).single()
        assertEquals(0.8, i.coverage!!, 1e-9)
        assertEquals(1.2, i.factor!!, 1e-9)
        assertEquals(7.2, i.per100Km!!, 1e-9)
        assertEquals(400.0, i.recordedKm, 1e-9)
        assertEquals("too much missing", 1.0, learn(36.0, trips = listOf(trip(0, 6.0, 100.0))), 0.0)
    }

    @Test fun `without odometer the fill-up counts less`() {
        fun learned(odometer: Double?) = FuelLearning.learn(car, listOf(fill(0, 40.0, odometer), fill(1, 36.0, odometer?.plus(500))), listOf(trip(0)))
        assertTrue(learned(null) in 1.05..learned(10_000.0) - 0.01)
        assertNull(FuelLearning.intervals(car, listOf(fill(0, 40.0, null), fill(1, 36.0, null)), listOf(trip(0))).single().coverage)
    }

    @Test fun `partial fillings belong to the next full one`() {
        val i = FuelLearning.intervals(car, listOf(fill(0, 40.0), fill(1, 10.0, full = false), fill(2, 26.0)), listOf(trip(0), trip(1))).single()
        assertEquals(36.0, i.amount, 1e-9)
        assertEquals(0.6, i.factor!!, 1e-9)
        assertTrue("never full", FuelLearning.intervals(car, listOf(fill(0, 40.0, full = false), fill(1, 30.0, full = false)), listOf(trip(0))).isEmpty())
    }

    @Test fun `order, other cars, demo and broken entries`() {
        val good = learn(36.0, 36.0)
        val fills = listOf(fill(2, 36.0), fill(0, 40.0), fill(1, 36.0), fill(1, 99.0).copy(carId = 2), fill(1, Double.NaN), fill(1, -5.0))
        val trips = listOf(trip(1), trip(0), trip(0).copy(carId = 2), trip(0).copy(demo = true), trip(0).copy(endMillis = 0))
        assertEquals(good, FuelLearning.learn(car, fills, trips), 1e-12)
    }

    @Test fun `filling up in the middle of a trip splits it`() {
        val long = trip(0).copy(startMillis = start, endMillis = start + 20 * day)
        val i = FuelLearning.intervals(car, List(3) { fill(it, 15.0, odometer = null) }, listOf(long))
        assertEquals(listOf(250.0, 250.0), i.map { it.recordedKm })
        assertEquals(listOf(1.0, 1.0), i.map { it.factor })
    }

    // Costs

    @Test fun `price of the time`() {
        val f = listOf(fill(1, 30.0).copy(pricePerUnit = 1.60), fill(2, 30.0).copy(pricePerUnit = 1.90), fill(3, 30.0).copy(pricePerUnit = Double.NaN), fill(3, 30.0).copy(carId = 9, pricePerUnit = 5.0))
        assertEquals(1.60, Costs.priceAt(start, car, f), 0.0)
        assertEquals(1.60, Costs.priceAt(start + 15 * day, car, f), 0.0)
        assertEquals(1.90, Costs.priceAt(start + 90 * day, car, f), 0.0)
        assertEquals(1.70, Costs.priceAt(start, car, emptyList()), 0.0)
        assertEquals(30 * 1.90, Costs.ofTrip(trip(3), car, f), 1e-9)
    }

    @Test fun `months by local time`() {
        val berlin = ZoneId.of("Europe/Berlin")
        val lateJanuary = Instant.parse("2026-01-31T22:30:00Z").toEpochMilli()   // 23:30 in Berlin
        val february = Instant.parse("2026-01-31T23:30:00Z").toEpochMilli()      // 00:30 in Berlin
        val trips = listOf(lateJanuary, february, february).map { trip(0).copy(startMillis = it, endMillis = it + 1000) } + trip(0).copy(demo = true)
        val months = Costs.perMonth(car, trips, listOf(FillUp(1, 1, february, 40.0, 1.50, true, null)), berlin)
        assertEquals(listOf(YearMonth.of(2026, 2), YearMonth.of(2026, 1)), months.map { it.month })
        assertEquals(listOf(2, 1), months.map { it.trips })
        assertEquals(1000.0, months[0].distanceKm, 1e-9)
        assertEquals(60 * 1.50, months[0].cost, 1e-9)
        assertEquals(60.0, months[0].paid, 1e-9)
        assertEquals(0.0, months[1].paid, 0.0)
        assertEquals("unknown zone", 1, Costs.perMonth(car, listOf(trip(0).copy(zoneId = "?")), emptyList(), berlin).size)
    }
}
