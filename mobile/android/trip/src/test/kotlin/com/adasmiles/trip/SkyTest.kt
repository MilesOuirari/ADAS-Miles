package com.adasmiles.trip

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.Instant

class SkyTest {
    private fun at(time: String) = Instant.parse(time).toEpochMilli()

    /** Published times of sunrise and sunset; day and night must differ three minutes before and after. */
    private fun changes(place: Pair<Double, Double>, utc: String, risesThen: Boolean) {
        val t = at(utc)
        val (lat, lon) = place
        assertEquals("before $utc", risesThen, Sky.isNight(t - 180_000, lat, lon))
        assertEquals("after $utc", !risesThen, Sky.isNight(t + 180_000, lat, lon))
    }

    private val berlin = 52.52 to 13.405
    private val sydney = -33.87 to 151.21
    private val tromso = 69.65 to 18.96

    @Test fun `sunrise and sunset in Berlin`() {
        changes(berlin, "2024-06-21T02:43:00Z", true)
        changes(berlin, "2024-06-21T19:33:00Z", false)
        changes(berlin, "2024-12-21T07:15:00Z", true)
        changes(berlin, "2024-12-21T14:54:00Z", false)
    }

    @Test fun `the next sunset`() {
        fun next(from: String, place: Pair<Double, Double>) = Sky.sunset(at(from), place.first, place.second)
        fun near(expected: String, from: String, place: Pair<Double, Double>) = assertEquals("from $from", at(expected).toDouble(), next(from, place)!!.toDouble(), 120_000.0)
        near("2024-06-21T19:33:00Z", "2024-06-21T00:30:00Z", berlin)
        near("2024-06-21T19:33:00Z", "2024-06-21T12:00:00Z", berlin)
        near("2024-06-21T19:33:00Z", "2024-06-21T19:25:00Z", berlin)
        near("2024-06-22T19:33:00Z", "2024-06-21T19:45:00Z", berlin)
        near("2024-12-21T14:54:00Z", "2024-12-20T16:00:00Z", berlin)
        near("2024-12-21T09:05:00Z", "2024-12-20T20:00:00Z", sydney)
        assertNull("midnight sun", next("2024-06-21T12:00:00Z", tromso))
        assertNull("polar night", next("2024-12-21T12:00:00Z", tromso))
    }

    @Test fun `southern half of the earth`() {
        changes(sydney, "2024-12-20T18:41:00Z", true)
        changes(sydney, "2024-12-21T09:05:00Z", false)
    }

    @Test fun `midnight sun and polar night`() {
        for (h in 0..23) {
            assertFalse(Sky.isNight(at("2024-06-21T%02d:00:00Z".format(h)), tromso.first, tromso.second))
            assertTrue(Sky.isNight(at("2024-12-21T%02d:00:00Z".format(h)), tromso.first, tromso.second))
        }
    }

    @Test fun `sun is highest over the equator at noon of the equinox`() {
        assertEquals(90.0, Sky.sunHeight(at("2024-03-20T12:07:00Z"), 0.0, 0.0), 0.5)
    }

    @Test fun `usual temperature follows season, hour, latitude and hemisphere`() {
        fun month(m: Int, lat: Double = 51.0) = (0..23).map { Sky.usualTemperature(at("2024-%02d-20T%02d:00:00Z".format(m, it)), lat, 10.0) }.average()
        assertEquals(0.9, month(1), 1.0)
        assertEquals(18.3, month(7), 1.0)
        assertEquals(9.3, (1..12).map { month(it) }.average(), 0.5)
        assertTrue(month(1, -34.0) > month(7, -34.0) + 8)
        assertEquals("no seasons at the equator", month(1, 0.0), month(7, 0.0), 0.5)
        val day = "2024-07-20T"
        assertTrue(Sky.usualTemperature(at(day + "14:20:00Z")) > Sky.usualTemperature(at(day + "02:20:00Z")) + 5)
    }
}
