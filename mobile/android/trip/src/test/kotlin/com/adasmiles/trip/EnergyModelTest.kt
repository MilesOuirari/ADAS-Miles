package com.adasmiles.trip

import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class EnergyModelTest {
    private val golf = CarProfile(energy = Energy.PETROL, massKg = 1380.0, dragAreaM2 = 0.61, powerKw = 96.0, displacementL = 1.5)
    private val diesel = CarProfile(energy = Energy.DIESEL, massKg = 1560.0, dragAreaM2 = 0.64, powerKw = 110.0, displacementL = 2.0)
    private val hybrid = CarProfile(energy = Energy.HYBRID, massKg = 1420.0, dragAreaM2 = 0.64, powerKw = 90.0, displacementL = 1.8)
    private val electric = CarProfile(energy = Energy.ELECTRIC, massKg = 1880.0, dragAreaM2 = 0.63, powerKw = 150.0, displacementL = 0.0)
    private val everyCar = listOf(golf, golf.copy(energy = Energy.LPG), diesel, hybrid, electric)
    private val alwaysOn = EnergyModel.Constants(idleShare = 1.0)

    private fun per100(car: CarProfile, kmh: Double, slope: Double = 0.0, temperature: Double = 15.0) =
        EnergyModel(car).apply { this.temperature = temperature }.steady(kmh / 3.6, slope) / (kmh / 3.6) * 100_000

    private fun EnergyModel.sum(speeds: List<Double>, slope: Double = 0.0) = speeds.zipWithNext { a, b -> step(a, b, slope, 1.0) }.sum()

    /** Typical values of car tests at an even speed. */
    @Test fun `even speeds give everyday figures`() {
        assertEquals(5.0, per100(golf, 80.0), 0.7)
        assertEquals(7.0, per100(golf, 120.0), 0.8)
        assertEquals(10.7, per100(golf, 160.0), 1.3)
        assertEquals(6.2, per100(diesel, 120.0), 0.8)
        assertEquals(24.5, per100(electric, 120.0), 2.5)
        assertEquals(16.0, per100(electric, 80.0), 2.0)
    }

    @Test fun `running engine at a standstill needs between half a litre and a bit more than a litre per hour`() {
        val byLitres = listOf(1.0, 1.5, 2.0, 3.0).map { EnergyModel(golf.copy(displacementL = it), alwaysOn).steady(0.0) * 3600 }
        assertEquals(byLitres.sorted(), byLitres)
        assertTrue(byLitres.toString(), byLitres[0] in 0.5..0.9 && byLitres[3] in 1.0..1.7)
        assertEquals(0.7, EnergyModel(golf).steady(0.0) / EnergyModel(golf, alwaysOn).steady(0.0), 1e-9)
    }

    @Test fun `rolling downhill in gear cuts off the fuel`() {
        for (car in listOf(golf, diesel)) {
            assertEquals(0.0, EnergyModel(car).steady(20.0, -0.06), 0.0)
            assertEquals(0.0, EnergyModel(car).step(20.0, 18.5, 0.0, 1.0), 0.0)
            assertTrue("walking pace keeps the engine running", EnergyModel(car).step(3.0, 2.0, 0.0, 1.0) > 0)
        }
    }

    @Test fun `braking charges the battery, but never gives back everything`() {
        for (car in listOf(hybrid, electric)) {
            val m = EnergyModel(car)
            val up = (0..20).map { it.toDouble() }
            assertTrue("gives back", m.step(20.0, 18.0, 0.0, 1.0) < 0)
            assertTrue("up and down costs", m.sum(up) + m.sum(up.reversed()) > 0.15 * m.sum(up))
        }
        assertTrue("no charging at walking pace", EnergyModel(electric).step(2.0, 1.0, 0.0, 1.0) > 0)
    }

    @Test fun `heavier, bigger, steeper, faster and colder need more`() {
        for (car in everyCar) {
            val base = per100(car, 100.0)
            assertTrue(per100(car.copy(massKg = car.massKg * 1.2), 100.0) > base * 1.02)
            assertTrue(per100(car.copy(dragAreaM2 = car.dragAreaM2 * 1.2), 100.0) > base * 1.04)
            assertTrue(per100(car, 100.0, 0.02) > base * 1.25)
            assertTrue(per100(car, 100.0, -0.02) < base * 0.8)
            assertTrue(per100(car, 130.0) > base * 1.15)
            assertTrue(per100(car, 100.0, temperature = -10.0) > base * 1.05)
        }
    }

    @Test fun `climbing costs the physical minimum and a realistic loss`() {
        // 1000 m up with 1380 kg are 3.76 kWh at the wheel
        val m = EnergyModel(golf)
        val extra = (m.steady(20.0, 0.05) - m.steady(20.0)) * (1000 / 0.05 / 20.0) * 8.6
        assertTrue("$extra kWh", extra in 3.76 / 0.42..3.76 / 0.28)
    }

    @Test fun `town traffic is worse for petrol than for hybrid and electric`() {
        val town = generateSequence { (0..13).map { it.toDouble() } + List(20) { 13.9 } + (13 downTo 0).map { it.toDouble() } + List(20) { 0.0 } }.take(20).flatten().toList()
        val km = town.sum() / 1000
        fun kwh(car: CarProfile) = EnergyModel(car).sum(town) * EnergyModel.unitKwh(car.energy) / km * 100
        assertTrue("petrol ${kwh(golf)}", kwh(golf) in 55.0..85.0)
        assertTrue("hybrid ${kwh(hybrid)}", kwh(hybrid) < 0.75 * kwh(golf))
        assertTrue("electric ${kwh(electric)}", kwh(electric) in 12.0..24.0)
    }

    @Test fun `step length hardly matters`() {
        for (car in everyCar) {
            val m = EnergyModel(car)
            val fine = (0 until 100).sumOf { m.step(10 + it * 0.1, 10.1 + it * 0.1, 0.0, 0.1) }
            val coarse = (0 until 10).sumOf { m.step(10.0 + it, 11.0 + it, 0.0, 1.0) }
            assertEquals(1.0, coarse / fine, 0.01)
        }
    }

    @Test fun `cold start costs once and less after a short stop`() {
        val m = EnergyModel(golf).apply { temperature = 5.0 }
        val whole = m.warmUp(0.0, 3600.0, null)
        assertTrue("$whole litres", whole in 0.02..0.06)
        assertEquals(whole, (0 until 3600).sumOf { m.warmUp(it.toDouble(), it + 1.0, null) }, 1e-9)
        assertTrue(m.warmUp(0.0, 3600.0, 0.25) < 0.1 * whole)
        assertEquals(whole, m.warmUp(0.0, 3600.0, 24.0), 0.01 * whole)
        assertTrue(EnergyModel(golf).apply { temperature = -10.0 }.warmUp(0.0, 3600.0, null) > whole)
        assertEquals(0.0, EnergyModel(electric).warmUp(0.0, 3600.0, null), 0.0)
        assertEquals("a nonsense rest does no harm", 0.0, m.warmUp(0.0, 3600.0, -5.0), 1e-12)
    }

    @Test fun `learned factor multiplies and stays within its limits`() {
        val one = per100(golf, 100.0)
        assertEquals(1.2, per100(golf.copy(learnedFactor = 1.2), 100.0) / one, 1e-9)
        assertEquals(1.6, per100(golf.copy(learnedFactor = 9.0), 100.0) / one, 1e-9)
        assertEquals(0.6, per100(golf.copy(learnedFactor = 0.01), 100.0) / one, 1e-9)
        for (bad in listOf(0.0, -1.0, Double.NaN, Double.POSITIVE_INFINITY)) assertEquals(1.0, per100(golf.copy(learnedFactor = bad), 100.0) / one, 1e-9)
    }

    @Test fun `official value moves the result half way, nonsense does not`() {
        val none = per100(golf, 100.0)
        val low = per100(golf.copy(officialPer100Km = 5.0), 100.0)
        val high = per100(golf.copy(officialPer100Km = 8.0), 100.0)
        assertTrue(low < none && none < high)
        assertEquals("weight 0.45", Math.pow(1.6, 0.45), high / low, 1e-6)
        for (bad in listOf(0.0, -3.0, 1.2, 60.0, Double.NaN, Double.POSITIVE_INFINITY)) assertEquals("$bad", none, per100(golf.copy(officialPer100Km = bad), 100.0), 1e-12)
    }

    @Test fun `electricity is counted at the socket`() {
        val battery = EnergyModel(electric, EnergyModel.Constants(charging = 1.0)).steady(25.0)
        assertEquals(battery / 0.9, EnergyModel(electric).steady(25.0), 1e-12)
    }

    @Test fun `CO2 and energy content per unit`() {
        assertEquals(listOf(2.37, 2.65, 2.37, 1.64, 0.344), Energy.entries.map { EnergyModel.co2PerUnit(it) })
        // Burning gives 0.23 to 0.28 kg per kWh for every liquid fuel; a mixed-up table would show here.
        for (e in listOf(Energy.PETROL, Energy.DIESEL, Energy.LPG)) assertTrue(EnergyModel.co2PerUnit(e) / EnergyModel.unitKwh(e) in 0.23..0.285)
    }

    @Test fun `nonsense in, finite numbers out`() {
        val strange = listOf(0.0, -5.0, Double.NaN, Double.POSITIVE_INFINITY, 1e12)
        for (x in strange) for (car in everyCar) {
            val m = EnergyModel(car.copy(massKg = x, dragAreaM2 = x, powerKw = x, displacementL = x))
            for (v in listOf(0.0, 10.0, 50.0)) assertTrue("$x at $v", m.steady(v).let { it.isFinite() && it in 0.0..0.2 })
            assertEquals(0.0, EnergyModel(car).step(x.takeIf { !it.isFinite() } ?: Double.NaN, 10.0, 0.0, 1.0), 0.0)
        }
        val m = EnergyModel(golf)
        assertEquals(m.steady(20.0), m.steady(20.0, Double.NaN), 0.0)
        assertEquals(0.0, m.step(10.0, 10.0, 0.0, 0.0), 0.0)
        assertEquals(0.0, m.step(10.0, 10.0, 0.0, -1.0), 0.0)
        m.temperature = Double.NaN
        assertEquals(10.0, m.temperature, 0.0)
        m.temperature = 500.0
        assertEquals(45.0, m.temperature, 0.0)
        assertNotEquals(0.0, m.steady(20.0), 0.0)
    }
}
