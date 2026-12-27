package com.adasmiles.trip

import com.adasmiles.contracts.*
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SavingsTest {
    private val golf = CarProfile(energy = Energy.PETROL, massKg = 1380.0, dragAreaM2 = 0.61, powerKw = 96.0, displacementL = 1.5)

    private fun saved(speeds: List<Double>, car: CarProfile = golf): Map<TipKind, Double> {
        val s = Savings(EnergyModel(car))
        speeds.zipWithNext { a, b -> s.add(a, b, 0.0, 1.0) }
        return s.byTip()
    }

    private fun ramp(from: Double, to: Double, change: Double) = generateSequence(from) { it + change }.takeWhile { if (change > 0) it < to else it > to }.toList() + to

    @Test fun `late braking wastes, rolling out does not`() {
        val hold = List(40) { 20.0 }
        val late = saved(hold + ramp(20.0, 0.0, -3.0) + List(5) { 0.0 })
        val early = saved(hold + ramp(20.0, 0.0, -0.8) + List(5) { 0.0 })
        val amount = late.getValue(TipKind.BRAKE_EARLIER)
        // Rolling out takes 250 m, of which the late braking needs 67: at most the fuel for the rest is saved.
        val most = EnergyModel(golf).steady(20.0) / 20 * 190
        assertTrue("$amount of $most", amount in 0.3 * most..most)
        assertEquals(emptyMap<TipKind, Double>(), early)
    }

    @Test fun `braking right after speeding up had no room to roll`() {
        assertEquals(null, saved(ramp(0.0, 20.0, 1.0) + ramp(17.0, 0.0, -3.0) + listOf(0.0, 0.0))[TipKind.BRAKE_EARLIER])
    }

    @Test fun `without room before it nothing is claimed, however the brake was pressed`() {
        val patterns = listOf(listOf(15.0, 10.0, 5.0, 4.0, 3.0, 2.0, 1.0, 0.0), listOf(19.0, 18.0, 17.0, 16.0, 12.0, 6.0, 0.0), listOf(14.0, 13.0, 7.0, 6.0, 0.0), listOf(16.0, 12.0, 8.0, 4.0, 0.0))
        for (e in Energy.entries) for (braking in patterns)
            assertEquals("$e $braking", null, saved(ramp(0.0, 20.0, 1.0) + braking + 0.0, golf.copy(energy = e))[TipKind.BRAKE_EARLIER])
    }

    @Test fun `long wait, not a red light`() {
        assertEquals(emptyMap<TipKind, Double>(), saved(List(60) { 0.0 }))
        assertEquals(EnergyModel(golf).steady(0.0) * 240, saved(List(301) { 0.0 }).getValue(TipKind.SWITCH_OFF_ENGINE), 1e-9)
        assertEquals("two red lights", emptyMap<TipKind, Double>(), saved(List(50) { 0.0 } + ramp(0.0, 5.0, 1.0) + ramp(5.0, 0.0, -1.0) + List(50) { 0.0 }))
    }

    @Test fun `gentle start never costs more than the brisk one`() {
        for (car in listOf(golf, golf.copy(energy = Energy.DIESEL), golf.copy(energy = Energy.HYBRID), golf.copy(energy = Energy.ELECTRIC))) for (a in listOf(2.0, 3.0, 5.0)) {
            val s = saved(List(3) { 0.0 } + ramp(0.0, 25.0, a) + List(30) { 25.0 }, car)
            assertTrue("$s", s.values.all { it > 0 && it < 0.03 })
        }
    }

    @Test fun `calm motorway has nothing to save`() = assertEquals(emptyMap<TipKind, Double>(), saved(List(600) { 33.0 }))
}
