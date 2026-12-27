package com.adasmiles.drive.incident

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.media.MediaMuxer
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.util.Log
import com.adasmiles.drive.camera.Frame
import com.adasmiles.drive.camera.FrameCopy
import com.adasmiles.drive.camera.FrameTap
import java.io.File
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Video of the moments before an incident. The analysed pictures are compressed by the phone's
 * video chip into a ring in memory; a file is written only when an incident is saved. It works
 * on a copy, on its own thread with low priority, and skips pictures when it falls behind, so the
 * warnings never wait for it. No sound is recorded.
 */
internal class IncidentRecorder(
    private val newFile: () -> File,
    /** Called with the finished file and its length in seconds. */
    private val onSaved: (File, Double) -> Unit,
    private val encoders: (width: Int, height: Int) -> VideoEncoder = ::ChipEncoder,
) : FrameTap {
    /** Off = nothing is kept, not even in memory. */
    @Volatile var enabled = false
        set(on) {
            if (field == on) return
            field = on
            if (!on) handler?.post { finishNow(); forget() }
        }

    private val busy = AtomicBoolean()
    private val copy = FrameCopy()
    private var thread: HandlerThread? = null
    @Volatile private var handler: Handler? = null

    // Recorder thread only
    private val ring = EncodedRing(KEEP_US, MAX_BYTES)
    private var encoder: VideoEncoder? = null
    private var shape = Triple(0, 0, 0)
    private var broken = false
    private val finish = Runnable { if (waiting) write() }
    private var waiting = false

    fun open() {
        if (thread != null) return
        thread = HandlerThread("miles-video", Process.THREAD_PRIORITY_BACKGROUND).also { it.start(); handler = Handler(it.looper) }
    }

    /** Ends the recorder; an incident that waits for its last seconds is saved now. */
    fun close() {
        val h = handler ?: return
        handler = null
        h.post { finishNow(); forget() }
        thread?.quitSafely()
        thread = null
    }

    override fun offer(frame: Frame) {
        val h = handler ?: return
        if (!enabled || !busy.compareAndSet(false, true)) return
        copy.take(frame)
        if (!h.post { try { encode() } finally { busy.set(false) } }) busy.set(false)
    }

    /** Saves what the ring holds after a few more seconds: what happens next matters too. */
    fun save() {
        handler?.post {
            if (!enabled || waiting) return@post
            waiting = true
            handler?.postDelayed(finish, AFTER_MS) ?: write()
        }
    }

    private fun encode() {
        if (broken || !enabled) return
        try {
            val now = Triple(copy.width, copy.height, copy.rotation)
            if (encoder == null || now != shape) {
                finishNow()
                forget()
                encoder = encoders(copy.width, copy.height)
                shape = now
            }
            encoder?.encode(copy, ring::add)
        } catch (e: Exception) {
            // Unusual encoder: the drive goes on without video.
            Log.e("miles", "video: $e")
            broken = true
            forget()
        }
    }

    private fun finishNow() {
        if (!waiting) return
        handler?.removeCallbacks(finish)
        write()
    }

    private fun write() {
        waiting = false
        val pictures = ring.content()
        val format = encoder?.format ?: return
        if (pictures.size < 2) return
        val file = newFile()
        try {
            encoder?.write(file, format, shape.third, pictures)
            onSaved(file, (pictures.last().micros - pictures.first().micros) * 1e-6)
        } catch (e: Exception) {
            Log.e("miles", "video file: $e")
            file.delete()
        }
    }

    private fun forget() {
        ring.clear()
        runCatching { encoder?.close() }
        encoder = null
    }

    companion object {
        const val AFTER_MS = 5_000L
        private const val KEEP_US = 30_000_000L
        private const val MAX_BYTES = 24_000_000
    }
}

/** Compresses pictures and writes them to a file. An interface, so the recorder can be tested. */
internal interface VideoEncoder {
    /** Known after the first compressed picture. */
    val format: MediaFormat?
    fun encode(picture: FrameCopy, out: (EncodedPicture) -> Unit)
    fun write(file: File, format: MediaFormat, rotation: Int, pictures: List<EncodedPicture>)
    fun close()
}

/** H.264 on the phone's video chip. */
internal class ChipEncoder(width: Int, height: Int) : VideoEncoder {
    private val codec = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
    private val info = MediaCodec.BufferInfo()
    override var format: MediaFormat? = null
        private set

    init {
        try {
            val f = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width and 1.inv(), height and 1.inv())
            f.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible)
            f.setInteger(MediaFormat.KEY_BIT_RATE, BITS_PER_SECOND)
            f.setInteger(MediaFormat.KEY_FRAME_RATE, 15)
            f.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2)
            f.setInteger(MediaFormat.KEY_PRIORITY, 1)
            codec.configure(f, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            codec.start()
        } catch (e: Exception) { codec.release(); throw e }
    }

    override fun encode(picture: FrameCopy, out: (EncodedPicture) -> Unit) {
        val index = codec.dequeueInputBuffer(INPUT_WAIT_US)
        if (index >= 0) {
            val image = codec.getInputImage(index)
            if (image == null) {
                codec.queueInputBuffer(index, 0, 0, 0, 0)
                error("no picture access")
            }
            val w = image.width
            val h = image.height
            val (y, u, v) = image.planes
            copyPlane(picture.y, picture.yStride, 1, w, h, y.buffer, y.rowStride, y.pixelStride)
            copyPlane(picture.u, picture.uvStride, picture.uvStep, w / 2, h / 2, u.buffer, u.rowStride, u.pixelStride)
            copyPlane(picture.v, picture.uvStride, picture.uvStep, w / 2, h / 2, v.buffer, v.rowStride, v.pixelStride)
            codec.queueInputBuffer(index, 0, w * h * 3 / 2, picture.nanos / 1000, 0)
        }
        while (true) {
            val i = codec.dequeueOutputBuffer(info, 0)
            if (i == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) { format = codec.outputFormat; continue }
            if (i < 0) return
            val buffer = codec.getOutputBuffer(i)
            if (buffer != null && info.size > 0 && info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0) {
                val data = ByteArray(info.size)
                buffer.position(info.offset)
                buffer.get(data)
                out(EncodedPicture(info.presentationTimeUs, info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0, data))
            }
            codec.releaseOutputBuffer(i, false)
        }
    }

    override fun write(file: File, format: MediaFormat, rotation: Int, pictures: List<EncodedPicture>) {
        val muxer = MediaMuxer(file.path, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
        try {
            muxer.setOrientationHint(rotation)
            val track = muxer.addTrack(format)
            muxer.start()
            val one = MediaCodec.BufferInfo()
            for (p in pictures) {
                one.set(0, p.data.size, p.micros - pictures.first().micros, if (p.key) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0)
                muxer.writeSampleData(track, ByteBuffer.wrap(p.data), one)
            }
            muxer.stop()
        } finally { muxer.release() }
    }

    override fun close() {
        try { codec.stop() } finally { codec.release() }
    }

    companion object {
        private const val BITS_PER_SECOND = 4_000_000
        private const val INPUT_WAIT_US = 10_000L

        /** Copies one plane between two layouts: rows and pixels may lie apart on both sides. */
        fun copyPlane(from: ByteArray, fromStride: Int, fromStep: Int, width: Int, height: Int, to: ByteBuffer, toStride: Int, toStep: Int) {
            val out = to.duplicate()
            for (row in 0 until height) {
                if (fromStep == 1 && toStep == 1) {
                    out.position(row * toStride)
                    out.put(from, row * fromStride, width)
                } else {
                    var f = row * fromStride
                    var t = row * toStride
                    repeat(width) { out.put(t, from[f]); f += fromStep; t += toStep }
                }
            }
        }
    }
}
