package com.adasmiles.drive.offroad

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.os.Bundle
import com.adasmiles.drive.camera.FrameCopy
import com.adasmiles.drive.incident.ChipEncoder.Companion.copyPlane
import com.adasmiles.drive.incident.EncodedPicture

/** Compresses pictures one after the other, without an end. An interface, so the recorder can be tested. */
internal interface RoadEncoder {
    /** Description of the stream with start codes; known when the first picture comes out. */
    val sets: ByteArray?
    /** False: the chip has no room, the picture is lost. `key`: the picture shall be one that a file can begin with. */
    fun encode(picture: FrameCopy, key: Boolean, out: (EncodedPicture) -> Unit): Boolean
    /** Brings out what is still inside. Afterwards only [close] is allowed. */
    fun finish(out: (EncodedPicture) -> Unit)
    fun close()
}

/** H.264 on the phone's video chip, like the one for incidents but with more room for detail. */
internal class ChipRoadEncoder(width: Int, height: Int) : RoadEncoder {
    private val codec = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
    private val info = MediaCodec.BufferInfo()
    override var sets: ByteArray? = null
        private set

    init {
        try {
            val f = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height)
            f.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible)
            f.setInteger(MediaFormat.KEY_BIT_RATE, BITS_PER_SECOND)
            f.setInteger(MediaFormat.KEY_FRAME_RATE, 20)
            f.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2)
            f.setInteger(MediaFormat.KEY_PRIORITY, 1)
            // Pictures come out in the order in which they went in. Phones before Android 10 do not know the key and do so anyway.
            f.setInteger("max-bframes", 0)
            f.setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_FULL)
            f.setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT601_PAL)
            f.setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
            codec.configure(f, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            codec.start()
        } catch (e: Exception) { codec.release(); throw e }
    }

    override fun encode(picture: FrameCopy, key: Boolean, out: (EncodedPicture) -> Unit): Boolean {
        val index = codec.dequeueInputBuffer(INPUT_WAIT_US)
        if (index >= 0) {
            if (key) codec.setParameters(Bundle().apply { putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0) })
            val image = codec.getInputImage(index) ?: error("no picture access")
            val w = image.width
            val h = image.height
            val (y, u, v) = image.planes
            copyPlane(picture.y, picture.yStride, 1, w, h, y.buffer, y.rowStride, y.pixelStride)
            copyPlane(picture.u, picture.uvStride, picture.uvStep, w / 2, h / 2, u.buffer, u.rowStride, u.pixelStride)
            copyPlane(picture.v, picture.uvStride, picture.uvStep, w / 2, h / 2, v.buffer, v.rowStride, v.pixelStride)
            codec.queueInputBuffer(index, 0, w * h * 3 / 2, picture.nanos / 1000, 0)
        }
        var more = true
        while (more) more = next(0, out)
        return index >= 0
    }

    override fun finish(out: (EncodedPicture) -> Unit) {
        val index = codec.dequeueInputBuffer(END_WAIT_US)
        if (index < 0) return
        codec.queueInputBuffer(index, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM)
        // A chip that never says "end" must not hold up the recorder.
        repeat(MOST_AT_END) { if (!next(END_WAIT_US, out) || info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0) return }
    }

    /** Passes on one result. False: there is none yet. */
    private fun next(wait: Long, out: (EncodedPicture) -> Unit): Boolean {
        val i = codec.dequeueOutputBuffer(info, wait)
        if (i == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) { sets = codec.outputFormat.let { it.bytes("csd-0") + it.bytes("csd-1") }; return true }
        if (i < 0) return i != MediaCodec.INFO_TRY_AGAIN_LATER
        var picture: EncodedPicture? = null
        val buffer = codec.getOutputBuffer(i)
        if (buffer != null && info.size > 0) {
            val data = ByteArray(info.size)
            buffer.position(info.offset)
            buffer.get(data)
            if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) sets = sets ?: data
            else picture = EncodedPicture(info.presentationTimeUs, info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0, data)
        }
        codec.releaseOutputBuffer(i, false)
        picture?.let(out)
        return true
    }

    private fun MediaFormat.bytes(key: String): ByteArray =
        getByteBuffer(key)?.duplicate()?.let { b -> b.rewind(); ByteArray(b.remaining()).also(b::get) } ?: ByteArray(0)

    override fun close() {
        try { codec.stop() } finally { codec.release() }
    }

    private companion object {
        /** Gravel and leaves need more than a road. Two hours fit into the 8 GB of a recording. */
        const val BITS_PER_SECOND = 8_000_000
        const val INPUT_WAIT_US = 10_000L
        const val END_WAIT_US = 100_000L
        const val MOST_AT_END = 60
    }
}
