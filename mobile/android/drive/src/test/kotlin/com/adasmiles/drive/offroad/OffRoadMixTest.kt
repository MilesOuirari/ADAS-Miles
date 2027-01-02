package com.adasmiles.drive.offroad

import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.OffRoadPacket
import com.adasmiles.contracts.OffRoadPacket.Slam
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.RecorderState
import com.adasmiles.contracts.WayBack
import com.adasmiles.contracts.WayBackState
import com.adasmiles.drive.sensors.Fix
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.Instant

class OffRoadMixTest {
    private val mix = OffRoadMix()
    private val noon = Instant.parse("2024-06-21T10:00:00Z").toEpochMilli()
    private fun fix(at: Double, speed: Float = 3f, accuracy: Float = 5f, heading: Float = 1f) = Fix((at * 1e9).toLong(), 52.52, 13.405, 100f, speed, heading, accuracy, 0.3f)
    private val reading = Reading(0.0, speed = 3.1f, heading = (-Math.PI / 2).toFloat(), altitude = 90f)
    private fun at(now: Double, core: OffRoadPacket.Moment? = null, r: Reading? = reading, fix: Fix? = null, shaking: Float? = 0.1f, oldZero: Boolean = false): OffRoad =
        mix.mix(now, noon, core, r, fix, shaking, oldZero, RecorderState())

    @Test fun `nothing known is nothing said`() {
        assertEquals(OffRoad(), at(1.0, r = null))
        val o = at(1.0)
        assertEquals("the speed of the drive is always there", 3.1f, o.speed)
        assertEquals(PlaceSource.NONE, o.place)
        assertNull("no course was ever seen", o.heading)
        assertNull("where?", o.sunset)
    }

    @Test fun `without SLAM GPS alone works`() {
        val o = at(10.0, fix = fix(9.5))
        assertEquals(PlaceSource.GPS, o.place); assertEquals(5f, o.placeSigma); assertEquals(270f, o.heading!!, 1e-3f); assertEquals(90f, o.altitude)
        assertEquals(Instant.parse("2024-06-21T19:33:00Z").toEpochMilli().toDouble(), o.sunset!!.toDouble(), 120_000.0)
        val later = at(20.0, fix = fix(9.5))
        assertEquals("an old fix is none", PlaceSource.NONE, later.place)
        assertEquals("the sun goes down all the same", o.sunset, later.sunset)
    }

    @Test fun `bad GPS is not the same as none`() {
        val o = at(21.0, coreSays(slam = Slam.OFF, placeSigma = 28f), fix = fix(20.9, accuracy = 40f))
        assertEquals(PlaceSource.ROUGH, o.place); assertEquals(28f, o.placeSigma)
        assertEquals(40f, at(21.0, fix = fix(20.9, accuracy = 40f)).placeSigma)
        assertEquals("accuracy not told", PlaceSource.ROUGH, at(21.0, fix = fix(20.9, accuracy = Float.NaN)).place)
        assertEquals("the camera knows it better", PlaceSource.ESTIMATED, at(21.0, coreSays(slam = Slam.TRACKING), fix = fix(20.9, accuracy = 40f)).place)
        assertEquals(PlaceSource.ROUGH, at(21.0, coreSays(slam = Slam.LOST), fix = fix(20.9, accuracy = 40f)).place)
        assertEquals("too old", PlaceSource.NONE, at(25.0, coreSays(slam = Slam.OFF), fix = fix(20.9, accuracy = 40f)).place)
    }

    @Test fun `no direction when the core has none`() {
        assertNull("the drive has a number even for a car that never moved", at(10.0, coreSays(heading = null), fix = fix(9.5)).heading)
        assertEquals("the core does not run", 270f, at(10.0, fix = fix(9.5)).heading!!, 1e-3f)
    }

    @Test fun `a zero of yesterday`() {
        assertTrue(at(1.0, coreSays(zeroed = true), oldZero = true).zeroOld)
        assertFalse(at(1.0, coreSays(zeroed = true)).zeroOld)
        assertFalse("there is none", at(1.0, coreSays(zeroed = false), oldZero = true).zeroOld)
    }

    @Test fun `who knows the place without GPS`() {
        for ((slam, place) in listOf(Slam.OFF to PlaceSource.NONE, Slam.STARTING to PlaceSource.STARTING, Slam.TRACKING to PlaceSource.ESTIMATED, Slam.COASTING to PlaceSource.COASTING, Slam.LOST to PlaceSource.LOST)) {
            val o = at(1.0, coreSays(slam = slam, speed = 2f))
            assertEquals(place, o.place)
            assertEquals("$slam", if (slam == Slam.TRACKING) 2f else 3.1f, o.speed)
        }
        assertEquals("GPS is the better one", PlaceSource.GPS, at(1.0, coreSays(), fix = fix(0.8)).place)
        assertEquals(3.1f, at(1.0, coreSays(), fix = fix(0.8)).speed)
        val o = at(1.0, coreSays(latitude = 52.5, longitude = 13.4, altitude = 321f, heading = 12f, placeSigma = 7f, climbed = 45f))
        assertEquals(listOf(321f, 12f, 7f, 45f), listOf(o.altitude, o.heading, o.placeSigma, o.climbed))
        assertTrue(o.sunset != null)
        assertEquals("how far off the way it may be is better than nothing", 9f, at(1.0, coreSays(way = WayBack(WayBackState.UNSURE, sigma = 9f))).placeSigma)
    }

    @Test fun `zero can be set only by a car that stands`() {
        assertTrue(at(1.0, coreSays(standing = true)).canZero)
        assertTrue("says GPS", at(1.0, coreSays(), fix = fix(1.0, speed = 0.1f)).canZero)
        assertFalse("the engine shakes", at(1.0, coreSays(), fix = fix(1.0, speed = 0.1f), shaking = 0.5f).canZero)
        assertFalse(at(1.0, coreSays(), fix = fix(1.0, speed = 2f)).canZero)
        assertFalse("nobody knows the speed", at(1.0, coreSays(), fix = fix(1.0, speed = Float.NaN)).canZero)
        assertFalse("no lean, no zero", at(1.0, coreSays(side = null, standing = true)).canZero)
        assertFalse(at(1.0, fix = fix(1.0, speed = 0f)).canZero)
    }

    @Test fun `the wish to go back is repeated`() {
        assertFalse(at(1.0).way.goingBack)
        val way = at(1.0, coreSays(way = WayBack(WayBackState.ON_WAY, goingBack = true, arrow = 20f))).way
        assertTrue(way.goingBack); assertEquals(20f, way.arrow)
    }
}
