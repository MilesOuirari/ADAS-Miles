package com.adasmiles.drive.accident

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import androidx.exifinterface.media.ExifInterface
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.GraphicsMode
import java.io.File

/** Pictures as a camera app would write them. */
internal object TestPhoto {
    /** The upper left quarter is red, the upper right one green, the rest blue. */
    fun write(file: File, width: Int, height: Int, orientation: Int = ExifInterface.ORIENTATION_NORMAL) {
        val b = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val c = Canvas(b)
        fun part(color: Int, x: Float, y: Float) = c.drawRect(x * width, y * height, width.toFloat(), height.toFloat(), Paint().apply { this.color = color })
        part(Color.RED, 0f, 0f)
        part(Color.GREEN, 0.5f, 0f)
        part(Color.BLUE, 0f, 0.5f)
        file.outputStream().use { b.compress(Bitmap.CompressFormat.JPEG, 95, it) }
        if (orientation != ExifInterface.ORIENTATION_NORMAL) ExifInterface(file).run { setAttribute(ExifInterface.TAG_ORIENTATION, "$orientation"); saveAttributes() }
    }
}

@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class PhotosTest {
    private val file = File(ApplicationProvider.getApplicationContext<Context>().cacheDir, "photo.jpg")

    private fun name(c: Int) = mapOf("red" to Color.red(c), "green" to Color.green(c), "blue" to Color.blue(c)).maxBy { it.value }.key
    /** Colours of the four corners, line by line. */
    private fun corners(b: Bitmap) = listOf(0.1f to 0.1f, 0.9f to 0.1f, 0.1f to 0.9f, 0.9f to 0.9f).map { (x, y) -> name(b.getPixel((x * b.width).toInt(), (y * b.height).toInt())) }

    @Test fun `every way to hold the camera ends upright`() {
        // What a picture with red, green / blue, blue on the disk has to look like.
        val wanted = mapOf(
            ExifInterface.ORIENTATION_NORMAL to listOf("red", "green", "blue", "blue"),
            ExifInterface.ORIENTATION_FLIP_HORIZONTAL to listOf("green", "red", "blue", "blue"),
            ExifInterface.ORIENTATION_ROTATE_180 to listOf("blue", "blue", "green", "red"),
            ExifInterface.ORIENTATION_FLIP_VERTICAL to listOf("blue", "blue", "red", "green"),
            ExifInterface.ORIENTATION_TRANSPOSE to listOf("red", "blue", "green", "blue"),
            ExifInterface.ORIENTATION_ROTATE_90 to listOf("blue", "red", "blue", "green"),
            ExifInterface.ORIENTATION_TRANSVERSE to listOf("blue", "green", "blue", "red"),
            ExifInterface.ORIENTATION_ROTATE_270 to listOf("green", "blue", "red", "blue"),
        )
        for ((orientation, colours) in wanted) {
            TestPhoto.write(file, 400, 300, orientation)
            val b = Photos.read(file, 200)!!
            assertEquals("orientation $orientation", colours, corners(b))
            val turned = orientation >= ExifInterface.ORIENTATION_TRANSPOSE
            assertEquals(if (turned) 150 to 200 else 200 to 150, b.width to b.height)
            assertEquals(b.width / b.height.toFloat(), Photos.shape(file)!!, 0.01f)
        }
    }

    @Test fun `large photos are made small while they are read`() {
        assertEquals("48 megapixels", 8, Photos.sampleFor(8000, 1000))
        assertEquals(4, Photos.sampleFor(7999, 1000))
        assertEquals(1, Photos.sampleFor(1999, 1000))
        for (longer in 1..9000 step 7) (longer / Photos.sampleFor(longer, 640)).let { assertTrue("$longer", it < 1280 && (it >= 640 || longer < 640)) }
        TestPhoto.write(file, 1500, 1000)
        assertEquals(600 to 400, Photos.read(file, 600)!!.let { it.width to it.height })
        TestPhoto.write(file, 90, 60)
        assertEquals("small ones stay as they are", 90 to 60, Photos.read(file, 600)!!.let { it.width to it.height })
    }

    @Test fun `something else is no picture`() {
        file.writeText("no picture at all")
        assertNull(Photos.read(file, 100))
        assertNull(Photos.shape(file))
        file.delete()
        assertNull(Photos.read(file, 100))
        assertNull(Photos.shape(file))
    }
}
