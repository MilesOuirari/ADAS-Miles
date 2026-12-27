package com.adasmiles.drive.camera

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Matrix
import android.graphics.Paint
import android.util.Log
import android.view.View
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.max

/**
 * Pictures for the optional camera view. It shows exactly the pictures that were analysed,
 * so boxes of [com.adasmiles.contracts.SeenRoadUser] fit, and opening or closing the view
 * never touches the camera. Without a visible view it does nothing.
 */
class CameraPicture internal constructor() {
    /** Width divided by height of the upright picture; null before the first one. */
    val shape: StateFlow<Float?> get() = shapeFlow
    private val shapeFlow = MutableStateFlow<Float?>(null)

    private val views = CopyOnWriteArraySet<CameraPictureView>()
    private val worker: ExecutorService by lazy { Executors.newSingleThreadExecutor { Thread(it, "miles-view") } }
    private val busy = AtomicBoolean()
    private val copy = FrameCopy()
    /** Three pictures in turn: one on the screen, one possibly still being drawn, one being filled. */
    private val pictures = arrayOfNulls<Bitmap>(3)
    private var next = 0

    internal class Shown(val bitmap: Bitmap, val rotation: Int)
    @Volatile internal var shown: Shown? = null
        private set

    internal fun show(view: CameraPictureView) { views += view }
    internal fun hide(view: CameraPictureView) { views -= view }

    internal val tap = FrameTap(::offer)

    private fun offer(frame: Frame) {
        shapeFlow.value = frame.lens.width.toFloat() / frame.lens.height
        if (views.isEmpty() || !busy.compareAndSet(false, true)) return
        copy.take(frame)
        worker.execute {
            try {
                next = (next + 1) % pictures.size
                val b = copy.toBitmap(LONGEST, pictures[next]).also { pictures[next] = it }
                shown = Shown(b, copy.rotation)
                views.forEach { it.postInvalidateOnAnimation() }
            } catch (e: RuntimeException) {
                // An unusual layout of the picture: no camera view, but the drive goes on.
                Log.e("miles", "camera view: $e")
            } finally { busy.set(false) }
        }
    }

    /** The camera stopped: an old picture must not look like a live one. */
    internal fun clear() {
        shown = null
        views.forEach { it.postInvalidateOnAnimation() }
    }

    internal companion object {
        const val LONGEST = 1280

        /** Turns the bitmap upright and fills the view; what does not fit is cut off evenly. */
        fun matrix(width: Int, height: Int, rotation: Int, viewWidth: Int, viewHeight: Int, out: Matrix) {
            val turned = rotation % 180 != 0
            val w = if (turned) height else width
            val h = if (turned) width else height
            val scale = max(viewWidth.toFloat() / w, viewHeight.toFloat() / h)
            out.setTranslate(-width / 2f, -height / 2f)
            out.postRotate(rotation.toFloat())
            out.postScale(scale, scale)
            out.postTranslate(viewWidth / 2f, viewHeight / 2f)
        }
    }
}

/** Android view for [CameraPicture]. Give it the shape of the picture and nothing is cut off. */
class CameraPictureView(context: Context, private val picture: CameraPicture) : View(context) {
    private val matrix = Matrix()
    private val paint = Paint(Paint.FILTER_BITMAP_FLAG)

    override fun onVisibilityAggregated(isVisible: Boolean) {
        super.onVisibilityAggregated(isVisible)
        if (isVisible) picture.show(this) else picture.hide(this)
    }

    override fun onDetachedFromWindow() {
        picture.hide(this)
        super.onDetachedFromWindow()
    }

    override fun onDraw(canvas: Canvas) {
        val s = picture.shown ?: return
        CameraPicture.matrix(s.bitmap.width, s.bitmap.height, s.rotation, width, height, matrix)
        canvas.drawBitmap(s.bitmap, matrix, paint)
    }
}
