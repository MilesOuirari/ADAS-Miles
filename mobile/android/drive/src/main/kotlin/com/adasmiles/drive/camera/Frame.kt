package com.adasmiles.drive.camera

import android.graphics.Bitmap
import java.nio.ByteBuffer
import kotlin.math.hypot
import kotlin.math.max

/** One camera picture (YUV 4:2:0). The buffers are only valid until the analysis returns. */
internal class Frame(
    /** Middle of the exposure, elapsedRealtimeNanos. */
    val nanos: Long,
    val y: ByteBuffer, val u: ByteBuffer, val v: ByteBuffer,
    val yStride: Int, val uvStride: Int, val uvStep: Int,
    val width: Int, val height: Int,
    /** Clockwise degrees to turn the buffer upright. */
    val rotation: Int,
    /** Of the upright picture. */
    val lens: PictureLens,
    /** Of the picture, and from the first to the last row of the buffer; 0 = not known. */
    val exposureNanos: Long = 0, val readoutNanos: Long = 0,
)

/** Someone who wants to see the pictures after they were analysed. Called on the vision thread: be quick. */
internal fun interface FrameTap { fun offer(frame: Frame) }

/** Own copy of a picture, reused, so slow work never holds back the camera. */
internal class FrameCopy {
    var nanos = 0L; private set
    var width = 0; private set
    var height = 0; private set
    var rotation = 0; private set
    var yStride = 0; private set
    var uvStride = 0; private set
    var uvStep = 1; private set
    var y = ByteArray(0); private set
    var u = ByteArray(0); private set
    var v = ByteArray(0); private set
    private var line = IntArray(0)

    fun take(f: Frame) {
        nanos = f.nanos; width = f.width; height = f.height; rotation = f.rotation
        yStride = f.yStride; uvStride = f.uvStride; uvStep = f.uvStep
        y = f.y.copyTo(y); u = f.u.copyTo(u); v = f.v.copyTo(v)
    }

    private fun ByteBuffer.copyTo(old: ByteArray): ByteArray {
        val b = duplicate()
        b.rewind()
        val a = if (old.size == b.remaining()) old else ByteArray(b.remaining())
        b.get(a)
        return a
    }

    /** Every how many pixels one is kept so that the picture is at most `longest` wide or high. */
    private fun step(longest: Int) = (max(width, height) + longest - 1) / longest

    /** Not turned. `old` is reused if it has the right size. BT.601 full range like in the core. */
    fun toBitmap(longest: Int, old: Bitmap?): Bitmap {
        val step = step(longest)
        val w = width / step
        val h = height / step
        val out = old?.takeIf { it.width == w && it.height == h && !it.isRecycled } ?: Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        if (line.size < w * h) line = IntArray(w * h)
        var i = 0
        for (row in 0 until h) {
            val yRow = row * step * yStride
            val cRow = row * step / 2 * uvStride
            for (col in 0 until w) {
                val x = col * step
                val c = cRow + x / 2 * uvStep
                val l = (y[yRow + x].toInt() and 255) shl 10
                val cb = (u[c].toInt() and 255) - 128
                val cr = (v[c].toInt() and 255) - 128
                val r = (l + 1436 * cr) shr 10
                val g = (l - 352 * cb - 731 * cr) shr 10
                val b = (l + 1815 * cb) shr 10
                line[i++] = -0x1000000 or (clip(r) shl 16) or (clip(g) shl 8) or clip(b)
            }
        }
        out.setPixels(line, 0, w, 0, 0, w, h)
        return out
    }

    private fun clip(v: Int) = if (v < 0) 0 else if (v > 255) 255 else v
}

/** Which cameras and sizes suit the job. */
internal object CameraChoice {
    /**
     * Index of the main camera among the back cameras from their opening angles over the
     * longer side [degrees]; an ultra-wide or tele lens is listed first on some phones.
     */
    fun main(angles: List<Float?>): Int = angles.indexOfFirst { it != null && it in 55f..88f }.coerceAtLeast(0)

    /** Best first: 4:3 close to 1280 x 960, then 16:9, then the rest. */
    fun <T> rank(sizes: List<T>, width: (T) -> Int, height: (T) -> Int): List<T> = sizes.sortedBy {
        val long = maxOf(width(it), height(it)).toFloat()
        val short = minOf(width(it), height(it)).toFloat()
        val shape = long / short
        val group = when { shape in 1.30f..1.36f -> 0; shape in 1.74f..1.80f -> 1; else -> 2 }
        // Too small costs range, too large only time: count missing pixels twice.
        val off = long / 1280f
        group * 0.25f + if (off < 1) 2 * (1 - off) else off - 1
    }

    /** Typical phone lens (26 mm on 35 mm film) if the phone says nothing useful. */
    fun typicalLens(width: Int, height: Int): PictureLens {
        val f = 26f / 43.27f * hypot(width.toFloat(), height.toFloat())
        return PictureLens(width, height, f, f, width / 2f, height / 2f)
    }
}
