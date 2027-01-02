package com.adasmiles.drive.camera

import android.content.Context
import android.graphics.Rect
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraMetadata
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.CaptureResult
import android.hardware.camera2.TotalCaptureResult
import android.os.Process
import android.os.SystemClock
import android.util.Log
import android.util.Range
import android.util.Size
import androidx.annotation.MainThread
import androidx.annotation.OptIn
import androidx.camera.camera2.interop.Camera2CameraControl
import androidx.camera.camera2.interop.Camera2CameraInfo
import androidx.camera.camera2.interop.Camera2Interop
import androidx.camera.camera2.interop.CaptureRequestOptions
import androidx.camera.camera2.interop.ExperimentalCamera2Interop
import androidx.camera.core.Camera
import androidx.camera.core.CameraInfo
import androidx.camera.core.CameraSelector
import androidx.camera.core.CameraState
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.ImageProxy
import androidx.camera.core.resolutionselector.AspectRatioStrategy
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.core.content.ContextCompat
import androidx.lifecycle.LifecycleOwner
import com.adasmiles.contracts.Problem
import com.adasmiles.drive.sensors.MountAxes
import com.adasmiles.drive.sensors.MountTurn
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import kotlin.math.atan
import kotlin.math.max

/** Pictures of the road. An interface, so the drive can be tested without a camera. */
internal interface RoadCamera {
    val problem: Problem?
    @MainThread fun open()
    @MainThread fun close()
    /** Call about once per second while open. */
    @MainThread fun second()
    fun tier(tier: Int)
    /** 15 to 20 pictures per second, however much the phone could do. */
    fun offRoad(on: Boolean) = Unit
}

/**
 * Main back camera through CameraX, one picture at a time on its own thread. Everything that
 * would bend the geometry or cost time is switched off: autofocus, stabilisation, zoom.
 */
@OptIn(ExperimentalCamera2Interop::class)
// The successors of these classes appeared in the same CameraX version and are experimental too.
@Suppress("DEPRECATION")
internal class CameraFeed(
    private val context: Context,
    private val owner: LifecycleOwner,
    private val turn: MountTurn,
    /** Vision thread; returns when the analysis is finished. */
    private val onFrame: (Frame) -> Unit,
) : RoadCamera {
    private val watch = CameraWatch()
    private val pace = PicturePace()
    private val exposures = ExposureLog()
    private var executor: ExecutorService? = null
    private var provider: ProcessCameraProvider? = null
    private var analysis: ImageAnalysis? = null
    private var camera: Camera? = null
    private var wanted = false
    @Volatile private var pictureAt = 0.0
    private var rates = PictureRate(emptyList())
    @Volatile private var ratesChanged = false

    // Facts about the open camera, written before the first picture arrives.
    @Volatile private var facts: Facts? = null
    @Volatile private var crop: SensorArea? = null

    private class Facts(val lens: SensorLens?, val orientation: Int, val realtime: Boolean)

    override val problem get() = watch.problem
    override fun tier(tier: Int) { pace.tier = tier }
    override fun offRoad(on: Boolean) { pace.offRoad = on }

    override fun open() {
        if (wanted) return
        wanted = true
        executor = Executors.newSingleThreadExecutor {
            Thread({ Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY); it.run() }, "miles-vision")
        }
        connect()
    }

    override fun close() {
        wanted = false
        release()
        // The picture in work may finish by itself; the engine waits for it before it closes.
        executor?.shutdown()
        executor = null
    }

    override fun second() {
        if (!wanted) return
        val now = seconds()
        if (pictureAt > 0 && now - pictureAt < 1.5) watch.picture(pictureAt)
        if (watch.retry(now)) { release(); connect() }
        if (ratesChanged) { ratesChanged = false; applyRate() }
    }

    private fun connect() {
        watch.opened(seconds())
        val future = ProcessCameraProvider.getInstance(context)
        future.addListener({
            if (!wanted) return@addListener
            try {
                provider = future.get()
                bind(future.get())
            } catch (e: Exception) {
                // Camera service down, no camera, or this combination is refused: try again later.
                Log.e(TAG, "camera: $e")
                watch.failed(seconds())
            }
        }, ContextCompat.getMainExecutor(context))
    }

    private fun release() {
        analysis?.let { a -> a.clearAnalyzer(); provider?.unbind(a) }
        camera?.cameraInfo?.cameraState?.removeObservers(owner)
        analysis = null
        camera = null
        pictureAt = 0.0
    }

    private fun bind(p: ProcessCameraProvider) {
        release()
        val selector = CameraSelector.Builder().requireLensFacing(CameraSelector.LENS_FACING_BACK)
            .addCameraFilter { list -> if (list.isEmpty()) list else listOf(list[CameraChoice.main(list.map(::openingAngle))]) }
            .build()
        val info = p.getCameraInfo(selector)
        val c2 = Camera2CameraInfo.from(info)
        rates = PictureRate(c2.getCameraCharacteristic(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES)
            ?.map { Rate(it.lower, it.upper) }.orEmpty())
        crop = null
        facts = Facts(
            sensorLens(c2), c2.getCameraCharacteristic(CameraCharacteristics.SENSOR_ORIENTATION) ?: 90,
            c2.getCameraCharacteristic(CameraCharacteristics.SENSOR_INFO_TIMESTAMP_SOURCE) == CameraMetadata.SENSOR_INFO_TIMESTAMP_SOURCE_REALTIME,
        )

        val builder = ImageAnalysis.Builder()
            .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
            .setOutputImageFormat(ImageAnalysis.OUTPUT_IMAGE_FORMAT_YUV_420_888)
            .setResolutionSelector(
                ResolutionSelector.Builder()
                    .setAspectRatioStrategy(AspectRatioStrategy.RATIO_4_3_FALLBACK_AUTO_STRATEGY)
                    .setResolutionStrategy(ResolutionStrategy(Size(1280, 960), ResolutionStrategy.FALLBACK_RULE_CLOSEST_HIGHER_THEN_LOWER))
                    .setResolutionFilter { sizes, _ -> CameraChoice.rank(sizes, Size::getWidth, Size::getHeight) }
                    .build(),
            )
        Camera2Interop.Extender(builder).apply {
            steady(c2)
            rates.rate?.let { setCaptureRequestOption(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(it.low, it.high)) }
            setSessionCaptureCallback(results)
        }
        val a = builder.build()
        a.setAnalyzer(executor ?: return, ::analyse)
        val c = p.bindToLifecycle(owner, selector, a)
        analysis = a
        camera = c
        c.cameraControl.setZoomRatio(1f)
        c.cameraInfo.cameraState.observe(owner, ::stateChanged)
        Log.i(TAG, "camera ${c2.cameraId}, picture ${a.resolutionInfo?.resolution}, rate ${rates.rate}, " +
            if (facts?.lens?.calibrated == true) "maker's calibration" else "lens from data sheet")
    }

    /** Focus at infinity and no stabilisation: both move the lens or cut the picture while driving. */
    private fun Camera2Interop.Extender<*>.steady(c2: Camera2CameraInfo) {
        val focusModes = c2.getCameraCharacteristic(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES) ?: IntArray(0)
        val nearest = c2.getCameraCharacteristic(CameraCharacteristics.LENS_INFO_MINIMUM_FOCUS_DISTANCE) ?: 0f
        if (nearest > 0f && CameraMetadata.CONTROL_AF_MODE_OFF in focusModes) {
            setCaptureRequestOption(CaptureRequest.CONTROL_AF_MODE, CameraMetadata.CONTROL_AF_MODE_OFF)
            setCaptureRequestOption(CaptureRequest.LENS_FOCUS_DISTANCE, 0f)
        }
        setCaptureRequestOption(CaptureRequest.CONTROL_VIDEO_STABILIZATION_MODE, CameraMetadata.CONTROL_VIDEO_STABILIZATION_MODE_OFF)
        val optical = c2.getCameraCharacteristic(CameraCharacteristics.LENS_INFO_AVAILABLE_OPTICAL_STABILIZATION) ?: IntArray(0)
        if (CameraMetadata.LENS_OPTICAL_STABILIZATION_MODE_OFF in optical) {
            setCaptureRequestOption(CaptureRequest.LENS_OPTICAL_STABILIZATION_MODE, CameraMetadata.LENS_OPTICAL_STABILIZATION_MODE_OFF)
        }
    }

    private fun applyRate() {
        val r = rates.rate ?: return
        val control = Camera2CameraControl.from(camera?.cameraControl ?: return)
        control.addCaptureRequestOptions(CaptureRequestOptions.Builder()
            .setCaptureRequestOption(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, Range(r.low, r.high)).build())
    }

    private val results = object : CameraCaptureSession.CaptureCallback() {
        override fun onCaptureCompleted(session: CameraCaptureSession, request: CaptureRequest, result: TotalCaptureResult) {
            val stamp = result.get(CaptureResult.SENSOR_TIMESTAMP) ?: return
            val exposure = result.get(CaptureResult.SENSOR_EXPOSURE_TIME) ?: 0
            exposures.add(stamp, exposure, result.get(CaptureResult.SENSOR_ROLLING_SHUTTER_SKEW) ?: 0)
            crop = result.get(CaptureResult.SCALER_CROP_REGION)?.area()
            if (exposure > 0 && rates.update(seconds(), exposure)) ratesChanged = true
        }
    }

    private fun analyse(image: ImageProxy) = image.use(::pass)

    private fun pass(image: ImageProxy) {
        val f = facts ?: return
        val stamp = image.imageInfo.timestamp
        val exposure = exposures.of(stamp)
        val nanos = CameraTime.toElapsed(stamp, f.realtime, SystemClock.elapsedRealtimeNanos(), System.nanoTime()) + exposure.shift
        pictureAt = seconds()
        if (image.planes.size < 3 || !pace.take(nanos)) return
        val (y, u, v) = image.planes
        val rotation = MountAxes.bufferRotation(f.orientation, turn.degrees)
        val lens = f.lens?.forBuffer(image.width, image.height, crop) ?: CameraChoice.typicalLens(image.width, image.height)
        onFrame(Frame(nanos, y.buffer, u.buffer, v.buffer, y.rowStride, u.rowStride, u.pixelStride,
            image.width, image.height, rotation, lens.turned(rotation), exposure.nanos, exposure.readout))
    }

    private fun stateChanged(s: CameraState) {
        when (s.error?.code) {
            null -> if (s.type == CameraState.Type.PENDING_OPEN) watch.taken()
            CameraState.ERROR_CAMERA_IN_USE, CameraState.ERROR_MAX_CAMERAS_IN_USE -> watch.taken()
            // CameraX repeats this one itself; if that does not help, the silence is noticed.
            CameraState.ERROR_OTHER_RECOVERABLE_ERROR -> Unit
            else -> watch.failed(seconds())
        }
    }

    private fun seconds() = SystemClock.elapsedRealtimeNanos() * 1e-9

    private companion object {
        const val TAG = "miles"

        fun Rect.area() = SensorArea(left.toFloat(), top.toFloat(), width().toFloat(), height().toFloat())

        fun sensorLens(c: Camera2CameraInfo): SensorLens? {
            val active = c.getCameraCharacteristic(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE) ?: return null
            val before = c.getCameraCharacteristic(CameraCharacteristics.SENSOR_INFO_PRE_CORRECTION_ACTIVE_ARRAY_SIZE) ?: active
            val pixels = c.getCameraCharacteristic(CameraCharacteristics.SENSOR_INFO_PIXEL_ARRAY_SIZE) ?: return null
            val mm = c.getCameraCharacteristic(CameraCharacteristics.SENSOR_INFO_PHYSICAL_SIZE) ?: return null
            val focal = c.getCameraCharacteristic(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS)?.firstOrNull() ?: return null
            if (active.isEmpty || pixels.width <= 0 || mm.width <= 0f || mm.height <= 0f || focal <= 0f) return null
            return SensorLens(
                active.width(), active.height(), pixels.width, pixels.height, mm.width, mm.height, focal,
                c.getCameraCharacteristic(CameraCharacteristics.LENS_INTRINSIC_CALIBRATION),
                (before.left - active.left).toFloat(), (before.top - active.top).toFloat(),
            )
        }

        /** Over the longer side in degrees. */
        fun openingAngle(info: CameraInfo): Float? {
            val c = Camera2CameraInfo.from(info)
            val mm = c.getCameraCharacteristic(CameraCharacteristics.SENSOR_INFO_PHYSICAL_SIZE) ?: return null
            val focal = c.getCameraCharacteristic(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS)?.firstOrNull() ?: return null
            return Math.toDegrees(2 * atan(max(mm.width, mm.height) / 2.0 / focal)).toFloat()
        }
    }
}
