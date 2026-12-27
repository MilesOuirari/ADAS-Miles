package com.adasmiles.trip

import com.adasmiles.contracts.*
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PracticeLogTest {
    private val start = 1_800_000_000_000L
    private fun drive(id: Long, km: Double, with: String, purpose: TripPurpose = TripPurpose.PRACTICE, demo: Boolean = false) = TripRecord(
        id, 1, start + id * 86_400_000, start + id * 86_400_000 + 3_600_000, "Europe/Vienna",
        TripTotals(distanceM = km * 1000, drivingS = 3000.0, standingS = 600.0, nightS = 900.0, motorwayM = km * 250),
        purpose = purpose, business = BusinessDetails(partner = with), demo = demo,
    )
    private val drives = listOf(
        drive(3, 40.0, "Anna"), drive(1, 10.0, "Ben "), drive(2, 20.0, "Anna"),
        drive(4, 99.0, "Anna", TripPurpose.PRIVATE), drive(5, 99.0, "Anna", demo = true),
    )

    @Test fun `sums practice drives only`() {
        val log = PracticeLog.of(drives)
        assertEquals(listOf(1L, 2L, 3L), log.rows.map { it.tripId })
        assertEquals(3, log.total.drives)
        assertEquals(70.0, log.total.distanceKm, 1e-9)
        assertEquals(3.0, log.total.hours, 1e-9)
        assertEquals(0.75, log.total.nightHours, 1e-9)
        assertEquals(17.5, log.total.motorwayKm, 1e-9)
        assertEquals(listOf("Anna", "Ben"), log.byCompanion.keys.toList())
        assertEquals(60.0, log.byCompanion.getValue("Anna").distanceKm, 1e-9)
    }

    @Test fun `rain stays unknown until entered`() {
        assertNull(PracticeLog.of(drives).total.rainHours)
        assertEquals(0.5, PracticeLog.of(drives, mapOf(2L to 0.5)).total.rainHours!!, 1e-9)
    }

    @Test fun `table with sum`() {
        val lines = PracticeLog.of(drives).csv(true).trim('\uFEFF').trim().lines()
        assertEquals(5, lines.size)
        assertTrue(lines[1], lines[1].contains(";Ben;;;10,0;60,0;15,0;2,5;;"))
        assertEquals("Summe;;;;;;70,0;180,0;45,0;17,5;;", lines[4])
    }

    @Test fun `nothing driven`() = assertEquals(PracticeLog.Sums(0, 0.0, 0.0, 0.0, 0.0, null), PracticeLog.of(emptyList()).total)
}
