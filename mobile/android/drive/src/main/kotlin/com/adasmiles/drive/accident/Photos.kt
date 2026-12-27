package com.adasmiles.drive.accident

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.graphics.RectF
import androidx.exifinterface.media.ExifInterface
import java.io.File
import java.io.IOException

/** Photos of the camera app are large and often lie on their side. */
object Photos {
    /**
     * The photo upright, its longer side at most [side] pixels; null if the file is no picture. Never needs more
     * memory than for four times as many pixels, however large the photo is.
     */
    fun read(file: File, side: Int): Bitmap? {
        val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeFile(file.path, options)
        val longer = maxOf(options.outWidth, options.outHeight)
        if (longer <= 0) return null
        options.inJustDecodeBounds = false
        options.inSampleSize = sampleFor(longer, side)
        val raw = BitmapFactory.decodeFile(file.path, options) ?: return null
        val m = upright(file)
        val scale = side / maxOf(raw.width, raw.height).toFloat()
        if (scale < 1) m.postScale(scale, scale)
        if (m.isIdentity) return raw
        return Bitmap.createBitmap(raw, 0, 0, raw.width, raw.height, m, true).also { if (it !== raw) raw.recycle() }
    }

    /** Largest power of two that leaves at least [side] pixels. */
    internal fun sampleFor(longer: Int, side: Int): Int {
        var n = 1
        while (longer / (n * 2) >= side) n *= 2
        return n
    }

    /** Width divided by height of the upright photo; null if the file is no picture. */
    fun shape(file: File): Float? {
        val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeFile(file.path, options)
        if (options.outWidth <= 0 || options.outHeight <= 0) return null
        val r = RectF(0f, 0f, options.outWidth.toFloat(), options.outHeight.toFloat()).also(upright(file)::mapRect)
        return r.width() / r.height()
    }

    /** Turns the picture the way the camera was held. */
    private fun upright(file: File): Matrix {
        val m = Matrix()
        val exif = try { ExifInterface(file) } catch (_: IOException) { return m }
        if (exif.isFlipped) m.postScale(-1f, 1f)
        m.postRotate(exif.rotationDegrees.toFloat())
        return m
    }
}
