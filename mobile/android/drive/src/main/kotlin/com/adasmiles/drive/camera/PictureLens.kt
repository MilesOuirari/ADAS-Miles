package com.adasmiles.drive.camera

import kotlin.math.abs

/** Pinhole model of a picture, in its own pixels. */
internal data class PictureLens(val width: Int, val height: Int, val fx: Float, val fy: Float, val cx: Float, val cy: Float) {
    /** The same lens after turning the picture clockwise by 0, 90, 180 or 270 degrees. */
    fun turned(degrees: Int): PictureLens = when (degrees) {
        90 -> PictureLens(height, width, fy, fx, height - cy, cx)
        180 -> PictureLens(width, height, fx, fy, width - cx, height - cy)
        270 -> PictureLens(height, width, fy, fx, cy, width - cx)
        else -> this
    }
}

/** A part of the sensor in pixels, counted from the top left of the active area. */
internal data class SensorArea(val left: Float, val top: Float, val width: Float, val height: Float)

/** What the phone says about its camera. Sizes in sensor pixels and millimetres. */
internal class SensorLens(
    val activeWidth: Int, val activeHeight: Int,
    val pixelsWidth: Int, val pixelsHeight: Int,
    val widthMm: Float, val heightMm: Float,
    val focalMm: Float,
    /** LENS_INTRINSIC_CALIBRATION: fx, fy, cx, cy, skew; null if the phone has none. */
    val calibration: FloatArray? = null,
    /** Where the calibration's origin lies within the active area. */
    val calibrationLeft: Float = 0f, val calibrationTop: Float = 0f,
) {
    /** True if the maker's calibration is used, false for the value from the data sheet. */
    val calibrated: Boolean get() = trusted() != null

    private val nominalFx get() = focalMm / widthMm * pixelsWidth
    private val nominalFy get() = focalMm / heightMm * pixelsHeight

    /** Some phones report zeros or values for another resolution: use only what fits the data sheet. */
    private fun trusted(): FloatArray? = calibration?.takeIf { c ->
        c.size >= 4 && c.take(4).all { it.isFinite() } &&
            abs(c[0] / nominalFx - 1) < 0.25f && abs(c[1] / nominalFy - 1) < 0.25f &&
            abs((c[2] + calibrationLeft) / activeWidth - 0.5f) < 0.1f &&
            abs((c[3] + calibrationTop) / activeHeight - 0.5f) < 0.1f
    }

    /**
     * Lens of a camera buffer. The camera cuts `crop` to the shape of the buffer, evenly
     * on both sides, and scales the rest to the buffer size. null = nonsense from the phone.
     */
    fun forBuffer(width: Int, height: Int, crop: SensorArea?): PictureLens? {
        val c = trusted()
        val fx = c?.get(0) ?: nominalFx
        val fy = c?.get(1) ?: nominalFy
        val cx = c?.let { it[2] + calibrationLeft } ?: (activeWidth / 2f)
        val cy = c?.let { it[3] + calibrationTop } ?: (activeHeight / 2f)
        val full = crop?.takeIf { it.width > 0 && it.height > 0 } ?: SensorArea(0f, 0f, activeWidth.toFloat(), activeHeight.toFloat())
        // One scale for both directions, the one that needs nothing outside the crop.
        val scale = maxOf(width / full.width, height / full.height)
        val left = full.left + (full.width - width / scale) / 2
        val top = full.top + (full.height - height / scale) / 2
        val lens = PictureLens(width, height, fx * scale, fy * scale, (cx - left) * scale, (cy - top) * scale)
        return lens.takeIf { width > 0 && height > 0 && it.fx.isFinite() && it.fy.isFinite() && it.fx > 0.3f * width && it.fx < 5f * width }
    }
}
