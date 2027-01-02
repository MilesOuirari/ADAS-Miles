package com.adasmiles.drive.offroad

import android.util.Log
import com.adasmiles.drive.camera.Frame
import com.adasmiles.drive.camera.FrameCopy
import com.adasmiles.drive.camera.PictureLens
import com.adasmiles.drive.incident.EncodedPicture
import java.io.File

/** A picture on its way from the camera to the video chip. */
internal class Shot {
    val copy = FrameCopy()
    var exposureNanos = 0L; private set
    var readoutNanos = 0L; private set
    lateinit var lens: PictureLens; private set

    fun take(f: Frame) { copy.take(f); exposureNanos = f.exposureNanos; readoutNanos = f.readoutNanos; lens = f.lens }
    val look get() = Look(copy.width and 1.inv(), copy.height and 1.inv(), copy.rotation, lens)
}

/** A change of any of these begins a new file. */
internal data class Look(val width: Int, val height: Int, val rotation: Int, val lens: PictureLens)

/**
 * Pictures become video files of one minute each, and frames.csv gets one line for every picture that is in a file: what the chip
 * left out has none. Only for the thread of the recorder. Errors of the storage come out as IOException.
 */
internal class RoadVideo(
    private val folder: File, private val encoders: (width: Int, height: Int) -> RoadEncoder, private val frames: NumberFile,
    private val nanos: () -> Long,
) {
    private class Inside(val micros: Long, val exposure: Double, val readout: Double)

    /** One entry per file, the last one may be growing. */
    val notes = ArrayList<VideoNote>()
    /** Pictures the chip did not take, swallowed, or lost when it failed. */
    var lost = 0L; private set
    /** The chip failed several times in a row: there will be no video. */
    var broken = false; private set
    val bytes get() = finishedBytes + (segment?.bytes ?: 0)

    private var encoder: RoadEncoder? = null
    private var look: Look? = null
    private var segment: SegmentWriter? = null
    private var finishedBytes = 0L
    private var began = 0L
    private var askedForKey = false
    private var lastMicros = Long.MIN_VALUE
    private var failures = 0
    private var tryAgainAt = Long.MIN_VALUE
    /** In the chip, oldest first. */
    private val inside = ArrayDeque<Inside>()
    /** In the file or soon there, without a line in frames.csv. */
    private val unlisted = ArrayDeque<Inside>()
    private var listed = 0

    fun add(shot: Shot) {
        val micros = shot.copy.nanos / 1000
        if (broken || nanos() < tryAgainAt || micros <= lastMicros) { lost++; return }
        // After a long break, such as a resting camera, the old file is finished: what it still holds would be at risk all the time.
        if (look != shot.look || (segment != null && micros - lastMicros > BREAK_US)) { end(); look = shot.look }
        lastMicros = micros
        inside += Inside(micros, shot.exposureNanos * 1e-9, shot.readoutNanos * 1e-9)
        try {
            val e = encoder ?: encoders(shot.look.width, shot.look.height).also { encoder = it }
            val key = segment != null && !askedForKey && micros - began >= MINUTE_US
            if (key) askedForKey = true
            if (!e.encode(shot.copy, key, ::take)) { inside.removeLast(); lost++ }
        } catch (e: RuntimeException) { failed(e) }
    }

    /** Ends the chip and the file. The next picture begins new ones. */
    fun end() {
        try { encoder?.finish(::take) } catch (e: RuntimeException) { Log.e("miles", "recorder: end of video: $e") } finally { letGo() }
    }

    private fun letGo() {
        runCatching { encoder?.close() }
        encoder = null
        lost += inside.size
        inside.clear()
        closeSegment()
    }

    private fun failed(e: RuntimeException) {
        Log.e("miles", "recorder: video: $e")
        letGo()
        // Another app may have taken the chip for a moment.
        broken = ++failures >= MOST_FAILURES
        tryAgainAt = nanos() + PAUSE_NS
    }

    /** One compressed picture comes out of the chip. */
    private fun take(p: EncodedPicture) {
        while (inside.isNotEmpty() && inside.first().micros < p.micros - ROUNDED_US) { inside.removeFirst(); lost++ }
        val picture = checkNotNull(inside.removeFirstOrNull()) { "a picture nobody sent" }
        if (p.key && (segment == null || picture.micros - began >= MINUTE_US)) { closeSegment(); openSegment(picture.micros) }
        // Without a key picture before it nobody could look at it.
        val s = segment ?: run { lost++; return }
        unlisted += picture
        s.add(EncodedPicture(picture.micros, p.key, p.data))
        list(s)
        failures = 0
    }

    private fun openSegment(micros: Long) {
        val l = checkNotNull(look)
        val sets = checkNotNull(encoder?.sets?.let(H264::sets)) { "no description of the stream" }
        val name = "video_%03d.mp4".format(java.util.Locale.ROOT, notes.size)
        segment = SegmentWriter(File(folder, name), Mp4Head(l.width, l.height, l.rotation, sets))
        notes += VideoNote(name, l.width, l.height, l.rotation, LensNote(l.lens), micros / 1e6)
        began = micros
        askedForKey = false
        listed = 0
    }

    private fun closeSegment() {
        val s = segment ?: return
        segment = null
        try { s.close() } finally {
            list(s)
            lost += unlisted.size
            unlisted.clear()
            finishedBytes += s.file.length()
            // Not even the first second got into the storage.
            if (s.written == 0) { s.file.delete(); notes.removeAt(notes.size - 1) }
        }
    }

    private fun list(s: SegmentWriter) {
        while (listed < s.written) {
            val p = unlisted.removeFirst()
            frames.add(p.micros, doubleArrayOf(p.exposure, p.readout, notes.size - 1.0, listed.toDouble()))
            listed++
        }
        notes[notes.size - 1] = notes.last().copy(pictures = listed)
    }

    companion object {
        private const val MINUTE_US = 60_000_000L
        /** Should a chip not give back the exact time: pictures lie much further apart. */
        private const val ROUNDED_US = 2_000L
        private const val BREAK_US = 5_000_000L
        private const val MOST_FAILURES = 3
        private const val PAUSE_NS = 3_000_000_000L

        /** 12 for "video_012.mp4". */
        fun number(name: String): Int? = name.removePrefix("video_").removeSuffix(".mp4").toIntOrNull()
    }
}
