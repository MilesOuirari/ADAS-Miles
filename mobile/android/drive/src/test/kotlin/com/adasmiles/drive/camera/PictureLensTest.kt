package com.adasmiles.drive.camera

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PictureLensTest {
    /** 4000 x 3000 pixels of 1.6 µm behind a 5.2 mm lens: f = 3250 px. */
    private fun sensor(calibration: FloatArray? = null, left: Float = 0f, top: Float = 0f) =
        SensorLens(4000, 3000, 4000, 3000, 6.4f, 4.8f, 5.2f, calibration, left, top)

    @Test fun `a 4 by 3 buffer is the whole sensor made smaller`() {
        val l = sensor().forBuffer(1280, 960, null)!!
        assertEquals(3250f * 0.32f, l.fx, 0.1f)
        assertEquals(3250f * 0.32f, l.fy, 0.1f)
        assertEquals(640f, l.cx, 0.01f)
        assertEquals(480f, l.cy, 0.01f)
    }

    @Test fun `a 16 by 9 buffer loses the same strip above and below`() {
        // Principal point 60 px right of and 40 px below the middle of the sensor.
        val l = sensor(floatArrayOf(3260f, 3255f, 2060f, 1540f, 0f)).forBuffer(1280, 720, null)!!
        assertEquals(3260f * 0.32f, l.fx, 0.01f)
        assertEquals(2060f * 0.32f, l.cx, 0.01f)
        // The strip shows sensor rows 375 to 2625.
        assertEquals((1540f - 375f) * 0.32f, l.cy, 0.01f)
    }

    @Test fun `a 4 by 3 buffer of a wide sensor loses the same strip left and right`() {
        val wide = SensorLens(4000, 2250, 4000, 2250, 6.4f, 3.6f, 5.2f, floatArrayOf(3250f, 3250f, 2060f, 1100f, 0f))
        val l = wide.forBuffer(1280, 960, null)!!
        val scale = 960f / 2250f
        assertEquals(3250f * scale, l.fx, 0.01f)
        // The strip shows sensor columns 500 to 3500.
        assertEquals((2060f - 500f) * scale, l.cx, 0.01f)
        assertEquals(1100f * scale, l.cy, 0.01f)
    }

    @Test fun `a crop region narrows the view`() {
        val l = sensor().forBuffer(1280, 960, SensorArea(1000f, 750f, 2000f, 1500f))!!
        assertEquals(3250f * 0.64f, l.fx, 0.1f)
        assertEquals(640f, l.cx, 0.01f)
        val off = sensor().forBuffer(1280, 960, SensorArea(0f, 0f, 2000f, 1500f))!!
        assertEquals("middle of the sensor lies at the lower right corner", 1280f, off.cx, 0.01f)
        assertEquals(960f, off.cy, 0.01f)
    }

    @Test fun `the calibration's own origin is respected`() {
        val l = sensor(floatArrayOf(3250f, 3250f, 2000f, 1500f, 0f), left = 16f, top = -8f).forBuffer(4000, 3000, null)!!
        assertEquals(2016f, l.cx, 0.01f)
        assertEquals(1492f, l.cy, 0.01f)
    }

    @Test fun `useless calibrations are ignored`() {
        val nominal = sensor().forBuffer(1280, 960, null)!!
        for (bad in listOf(
            floatArrayOf(0f, 0f, 0f, 0f, 0f), floatArrayOf(Float.NaN, 3250f, 2000f, 1500f, 0f),
            floatArrayOf(1040f, 1040f, 640f, 480f, 0f), floatArrayOf(3250f, 3250f, 500f, 1500f, 0f), floatArrayOf(3250f),
        )) {
            assertFalse(sensor(bad).calibrated)
            assertEquals(nominal, sensor(bad).forBuffer(1280, 960, null))
        }
        assertTrue(sensor(floatArrayOf(3260f, 3255f, 2060f, 1540f, 0f)).calibrated)
    }

    @Test fun `nonsense gives no lens instead of a wrong one`() {
        assertNull(SensorLens(4000, 3000, 4000, 3000, 6.4f, 4.8f, 0f).forBuffer(1280, 960, null))
        assertNull(SensorLens(4000, 3000, 4000, 3000, 0f, 0f, 5.2f).forBuffer(1280, 960, null))
        assertNotNull("empty crop = whole sensor", sensor().forBuffer(1280, 960, SensorArea(0f, 0f, 0f, 0f)))
    }

    /** Follows a sensor pixel through crop, scale and turn, and compares with the lens of the upright picture. */
    @Test fun `a direction hits the same scene point in all four rotations`() {
        val b = PictureLens(1280, 960, 1000f, 1010f, 650f, 470f)
        val dx = 0.21f; val dy = -0.13f                       // direction in the buffer's own axes
        val u = b.cx + b.fx * dx; val v = b.cy + b.fy * dy
        for (degrees in listOf(0, 90, 180, 270)) {
            val t = b.turned(degrees)
            // Where the pixel goes when the picture is turned clockwise, and the direction with it.
            val (pu, pv, d) = when (degrees) {
                90 -> Triple(960 - v, u, -dy to dx)
                180 -> Triple(1280 - u, 960 - v, -dx to -dy)
                270 -> Triple(v, 1280 - u, dy to -dx)
                else -> Triple(u, v, dx to dy)
            }
            assertEquals("u at $degrees", pu, t.cx + t.fx * d.first, 1e-3f)
            assertEquals("v at $degrees", pv, t.cy + t.fy * d.second, 1e-3f)
            assertEquals(if (degrees % 180 == 0) 1280 to 960 else 960 to 1280, t.width to t.height)
        }
        assertEquals(b, b.turned(90).turned(270))
        assertEquals(b, b.turned(180).turned(180))
    }
}
