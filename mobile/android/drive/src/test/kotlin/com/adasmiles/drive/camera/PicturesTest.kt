package com.adasmiles.drive.camera

import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.Matrix
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotSame
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.nio.ByteBuffer
import kotlin.math.abs

/** A picture in one colour, optionally with a bright corner at the upper left of the buffer. */
internal fun testFrame(
    width: Int = 64, height: Int = 48, rotation: Int = 0, nanos: Long = 1, y: Int = 100, u: Int = 128, v: Int = 128,
    padding: Int = 16, uvStep: Int = 2, corner: Int? = null,
): Frame {
    val yStride = width + padding
    val uvStride = width / 2 * uvStep + padding
    val yData = ByteBuffer.allocateDirect(yStride * (height - 1) + width)
    while (yData.hasRemaining()) yData.put(y.toByte())
    if (corner != null) for (r in 0 until height / 4) for (c in 0 until width / 4) yData.put(r * yStride + c, corner.toByte())
    fun chroma(value: Int) = ByteBuffer.allocateDirect(uvStride * (height / 2 - 1) + (width / 2 - 1) * uvStep + 1).also { while (it.hasRemaining()) it.put(value.toByte()) }
    yData.rewind()
    return Frame(nanos, yData, chroma(u).apply { rewind() }, chroma(v).apply { rewind() }, yStride, uvStride, uvStep, width, height, rotation,
        CameraChoice.typicalLens(width, height).turned(rotation))
}

@RunWith(AndroidJUnit4::class)
class PicturesTest {
    private fun assertColor(wanted: Int, got: Int) = assertTrue(
        "%08x instead of %08x".format(got, wanted),
        abs(Color.red(wanted) - Color.red(got)) < 4 && abs(Color.green(wanted) - Color.green(got)) < 4 && abs(Color.blue(wanted) - Color.blue(got)) < 4,
    )

    @Test fun `colours are converted, with and without padding`() {
        for (step in 1..2) for (padding in listOf(0, 32)) {
            fun color(y: Int, u: Int, v: Int) = FrameCopy().run {
                take(testFrame(y = y, u = u, v = v, padding = padding, uvStep = step)); toBitmap(1280, null).getPixel(63, 47)
            }
            assertColor(Color.rgb(100, 100, 100), color(100, 128, 128))
            assertColor(Color.rgb(255, 0, 0), color(76, 85, 255))
            assertColor(Color.rgb(0, 0, 255), color(29, 255, 107))
            assertColor(Color.WHITE, color(255, 128, 128))
        }
    }

    @Test fun `large pictures are made smaller and bitmaps used again`() {
        val c = FrameCopy()
        c.take(testFrame(width = 1920, height = 1080))
        val b = c.toBitmap(1280, null)
        assertEquals(960 to 540, b.width to b.height)
        assertSame(b, c.toBitmap(1280, b))
        c.take(testFrame())
        val other = c.toBitmap(1280, b)
        assertNotSame(b, other)
        assertEquals(64, other.width)
    }

    @Test fun `the copy does not change with the camera's buffer`() {
        val f = testFrame(y = 100)
        val c = FrameCopy()
        c.take(f)
        f.y.put(0, 0)
        assertEquals(100, c.y[0].toInt())
        assertEquals("the camera's buffer is left as it was", 0, f.y.position())
    }

    @Test fun `the camera view shows the corner where it belongs`() {
        // Upper left corner of the buffer after turning clockwise.
        val corners = mapOf(0 to (0 to 0), 90 to (1 to 0), 180 to (1 to 1), 270 to (0 to 1))
        for ((rotation, corner) in corners) {
            val m = Matrix()
            val upright = if (rotation % 180 == 0) 640 to 480 else 480 to 640
            CameraPicture.matrix(64, 48, rotation, upright.first, upright.second, m)
            val p = floatArrayOf(0f, 0f)
            m.mapPoints(p)
            assertArrayEquals("$rotation", floatArrayOf(corner.first * upright.first.toFloat(), corner.second * upright.second.toFloat()), p, 0.01f)
        }
    }

    @Test fun `the view is filled and evenly cut`() {
        val m = Matrix()
        CameraPicture.matrix(64, 48, 0, 1000, 480, m)
        val p = floatArrayOf(0f, 0f, 64f, 48f)
        m.mapPoints(p)
        assertArrayEquals(floatArrayOf(0f, 240 - 375f, 1000f, 240 + 375f), p, 0.01f)
    }

    @Test fun `without a view nothing is converted, only the shape is known`() {
        val picture = CameraPicture()
        picture.tap.offer(testFrame(rotation = 90))
        assertEquals(48f / 64f, picture.shape.value!!, 1e-6f)
        assertEquals(null, picture.shown)
    }

    @Test fun `time to convert a full picture`() {
        val c = FrameCopy()
        val f = testFrame(1280, 960)
        var b: Bitmap? = null
        val times = (0 until 40).map {
            val t = System.nanoTime(); c.take(f); val copied = System.nanoTime(); b = c.toBitmap(1280, b)
            (copied - t) / 1e6 to (System.nanoTime() - copied) / 1e6
        }.drop(10)
        println("copy ${times.map { it.first }.sorted()[15]} ms, bitmap ${times.map { it.second }.sorted()[15]} ms")
        assertTrue(times.map { it.first }.sorted()[15] < 20)
    }
}
