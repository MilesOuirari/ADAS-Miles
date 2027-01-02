package com.adasmiles.drive.offroad

import android.util.Log
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.RecorderState
import com.adasmiles.drive.camera.Frame
import java.io.File
import java.io.IOException
import java.time.Instant
import java.util.concurrent.ConcurrentLinkedDeque
import java.util.concurrent.ConcurrentLinkedQueue
import java.util.concurrent.CountDownLatch
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

/** What a recording needs from the phone, and its limits. */
internal class RecorderParts(
    val encoders: (width: Int, height: Int) -> RoadEncoder,
    val nanos: () -> Long,
    val thread: (Runnable) -> Thread,
    val maxSeconds: Int = 2 * 3600,
    val maxBytes: Long = 8_000_000_000,
    /** The phone itself needs the rest. */
    val minFree: Long = 2_000_000_000,
    /** How often numbers go to the storage: a killed process loses as much. */
    val stepMs: Long = 500,
)

/**
 * One recording from start to end, with a thread of its own. Whoever brings pictures or numbers only puts them into a queue and never
 * waits for a lock; when a queue is full, they are lost and counted. Twice per second the numbers go to the storage.
 */
internal class Recording(private val folders: RecordingFolders, private val parts: RecorderParts, private val about: RecordingInfo, hot: Boolean) {
    private class Row(val table: Table, val micros: Long, val values: DoubleArray)

    @Volatile var state = RecorderState(if (hot) RecorderMode.PAUSED_HOT else RecorderMode.RUNNING); private set
    /** Pictures and numbers are wanted now. */
    @Volatile private var taking = false
    private val rows = ConcurrentLinkedQueue<Row>()
    private val rowCount = AtomicInteger()
    private val lostRows = AtomicLong()
    private val shots = ConcurrentLinkedQueue<Shot>()
    /** Used like a pile: most of the time one or two are enough, and the others never get any memory. */
    private val freeShots = ConcurrentLinkedDeque(List(SHOTS) { Shot() })
    private val lostShots = AtomicLong()
    private val worker = ScheduledThreadPoolExecutor(1, parts.thread)
    private val done = CountDownLatch(1)

    // Only for the thread of the recorder
    private var folder: File? = null
    private val tables = HashMap<Table, NumberFile>()
    private var video: RoadVideo? = null
    private lateinit var note: RecordingNote
    private var over = false
    private var paused = hot
    /** Recorded up to the last pause, and the beginning of the present piece. */
    private var nanosBefore = 0L
    private var pieceFrom = 0L
    private var notedAt = 0L

    init {
        worker.execute { guarded(::begin) }
        worker.scheduleWithFixedDelay({ guarded(::step) }, parts.stepMs, parts.stepMs, TimeUnit.MILLISECONDS)
    }

    fun number(table: Table, micros: Long, values: DoubleArray) {
        if (!taking) return
        if (rowCount.incrementAndGet() > MOST_ROWS) { rowCount.decrementAndGet(); lostRows.incrementAndGet(); return }
        rows += Row(table, micros, values)
    }

    fun lostNumber() { if (taking) lostRows.incrementAndGet() }

    fun picture(f: Frame) {
        if (!taking) return
        val shot = freeShots.pollFirst() ?: run { lostShots.incrementAndGet(); return }
        try { shot.take(f) } catch (e: RuntimeException) { freeShots.addFirst(shot); lostShots.incrementAndGet(); throw e }
        shots += shot
        post(::encode)
    }

    fun pause(hot: Boolean) {
        if (hot) taking = false
        post { if (hot != paused) { if (hot) halt() else goOn() } }
    }

    fun stop() {
        taking = false
        post { end(RecorderMode.OFF, "stopped") }
    }

    /** Waits until everything is in the files. */
    fun join(millis: Long): Boolean = done.await(millis, TimeUnit.MILLISECONDS)

    private fun post(work: () -> Unit) { try { worker.execute { guarded(work) } } catch (e: RejectedExecutionException) { /* It has ended. */ } }

    private fun guarded(work: () -> Unit) {
        if (over) return
        try { work() }
        catch (e: IOException) {
            Log.e("miles", "recorder: $e")
            if (folders.free() < FULL_BYTES) end(RecorderMode.FULL, "no room left") else end(RecorderMode.FAILED, "error of the storage")
        } catch (e: Exception) { Log.e("miles", "recorder", e); end(RecorderMode.FAILED, "error") }
        catch (e: OutOfMemoryError) { Log.e("miles", "recorder: $e"); end(RecorderMode.FAILED, "no memory") }
    }

    private fun begin() {
        if (folders.free() < parts.minFree) { end(RecorderMode.FULL, "no room left"); return }
        val millis = folders.millis()
        val now = parts.nanos()
        val f = folders.create(this, millis)
        folder = f
        note = RecordingNote(app = about.appVersion, phone = about.phone, rotation = about.rotation,
            start = Instant.ofEpochMilli(millis).toString(), startMillis = millis, t0 = now / 1000 / 1e6)
        if (paused) note = note.copy(pauses = listOf(PauseNote(note.t0)))
        note.write(f)
        for (t in Table.entries) tables[t] = NumberFile(f, t).also { it.write() }
        video = RoadVideo(f, parts.encoders, tables.getValue(Table.FRAMES), parts.nanos)
        pieceFrom = now
        notedAt = now
        taking = !paused
    }

    private fun encode() {
        val shot = shots.poll() ?: return
        try { if (!paused) video?.add(shot) } finally { freeShots.addFirst(shot) }
        if (video?.broken == true) end(RecorderMode.FAILED, "the video chip does not work")
    }

    private fun step() {
        if (folder == null) return
        val now = parts.nanos()
        writeRows()
        state = RecorderState(if (paused) RecorderMode.PAUSED_HOT else RecorderMode.RUNNING, (recorded(now) / 1_000_000_000).toInt(), bytes())
        when {
            state.seconds >= parts.maxSeconds -> end(RecorderMode.FULL, "longest time reached")
            state.bytes >= parts.maxBytes -> end(RecorderMode.FULL, "largest size reached")
            folders.free() < parts.minFree -> end(RecorderMode.FULL, "no room left")
            now - notedAt >= NOTE_NS -> writeNote(now)
        }
    }

    private fun writeRows() {
        while (true) {
            val r = rows.poll() ?: break
            rowCount.decrementAndGet()
            tables[r.table]?.add(r.micros, r.values)
        }
        tables.values.forEach { it.write() }
    }

    private fun recorded(now: Long) = nanosBefore + if (paused) 0 else now - pieceFrom
    private fun bytes() = tables.values.sumOf { it.bytes } + (video?.bytes ?: 0)

    private fun writeNote(now: Long, end: String? = null) {
        val v = video
        note = note.copy(
            end = end, seconds = recorded(now) / 1_000_000 / 1e3, t = now / 1000 / 1e6, videos = v?.notes?.toList().orEmpty(),
            lost = LostNote(lostShots.get(), v?.lost ?: 0, lostRows.get()),
        )
        notedAt = now
        folder?.let(note::write)
    }

    /** The chip for video makes heat as well: it is given back. */
    private fun halt() {
        // Once more: the beginning may have run after the call.
        taking = false
        val now = parts.nanos()
        writeRows()
        video?.end()
        nanosBefore = recorded(now)
        paused = true
        if (folder == null) return
        note = note.copy(pauses = note.pauses + PauseNote(now / 1000 / 1e6))
        writeNote(now)
        step()
    }

    private fun goOn() {
        val now = parts.nanos()
        paused = false
        pieceFrom = now
        if (folder == null) return
        if (note.pausing) note = note.copy(pauses = note.pauses.dropLast(1) + note.pauses.last().copy(to = now / 1000 / 1e6))
        writeNote(now)
        step()
        taking = !over
    }

    private fun end(mode: RecorderMode, why: String) {
        over = true
        taking = false
        val now = parts.nanos()
        // One step that fails must not prevent the next.
        fun carefully(work: () -> Unit) { try { work() } catch (e: Exception) { Log.e("miles", "recorder: end: $e") } }
        val f = folder
        if (f != null) {
            carefully { video?.end() }
            carefully(::writeRows)
            tables.values.forEach { carefully(it::close) }
            carefully { writeNote(now, why) }
            if (RecordingRepair.isEmpty(f)) f.deleteRecursively()
            folders.ended(f)
        }
        state = if (mode == RecorderMode.OFF || f == null) RecorderState(mode) else RecorderState(mode, (recorded(now) / 1_000_000_000).toInt(), bytes())
        rows.clear()
        shots.clear()
        freeShots.clear()
        worker.shutdown()
        done.countDown()
    }

    private companion object {
        /** A third of a second of pictures at 20 per second. */
        const val SHOTS = 6
        /** About 20 seconds of all sensors. */
        const val MOST_ROWS = 10_000
        const val NOTE_NS = 10_000_000_000L
        /** Less than this, and an error when writing has an obvious reason. */
        const val FULL_BYTES = 50_000_000L
    }
}
