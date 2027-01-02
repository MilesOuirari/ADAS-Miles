package com.adasmiles.drive.offroad

import android.os.Process
import android.os.SystemClock
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.RecorderState
import com.adasmiles.drive.camera.Frame
import kotlin.math.roundToLong

/**
 * Off-road recorder: video files of one minute and lists of numbers in a folder. While it is off there is no thread and no memory.
 * Every recording has its own [Recording], so a new one can begin while the last one still writes its end.
 */
internal class SegmentRecorder(
    private val folders: RecordingFolders,
    private val parts: RecorderParts = RecorderParts(::ChipRoadEncoder, SystemClock::elapsedRealtimeNanos, ::thread),
) : OffRoadRecorder {
    @Volatile private var now: Recording? = null
    private var hot = false

    override val state get() = now?.state ?: RecorderState()

    @Synchronized override fun start(about: RecordingInfo) {
        if (state.mode == RecorderMode.RUNNING || state.mode == RecorderMode.PAUSED_HOT) return
        now = Recording(folders, parts, about, hot)
    }

    @Synchronized override fun stop() {
        now?.stop()
        now = null
    }

    @Synchronized override fun pause(hot: Boolean) {
        if (this.hot == hot) return
        this.hot = hot
        now?.pause(hot)
    }

    override fun picture(frame: Frame) { now?.picture(frame) }
    override fun accel(nanos: Long, x: Float, y: Float, z: Float) { now?.number(Table.ACCEL, nanos / 1000, doubleArrayOf(x.toDouble(), y.toDouble(), z.toDouble())) }
    override fun gyro(nanos: Long, x: Float, y: Float, z: Float) { now?.number(Table.GYRO, nanos / 1000, doubleArrayOf(x.toDouble(), y.toDouble(), z.toDouble())) }

    override fun gps(nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float, heading: Float, accuracy: Float, speedAccuracy: Float) {
        now?.number(Table.GPS, nanos / 1000, doubleArrayOf(lat, lon,
            speed.toDouble(), altitude.toDouble(), heading.toDouble(), accuracy.toDouble(), speedAccuracy.toDouble()))
    }

    override fun pressure(nanos: Long, hpa: Float) { now?.number(Table.PRESSURE, nanos / 1000, doubleArrayOf(hpa.toDouble())) }

    override fun slam(row: DoubleArray) {
        val r = now ?: return
        if (row.size == Table.SLAM.decimals.size + 1 && row[0].isFinite()) r.number(Table.SLAM, (row[0] * 1e6).roundToLong(), row.copyOfRange(1, row.size))
        else r.lostNumber()
    }

    override fun close() = stop()

    private companion object {
        /** Behind the warnings and the networks, but not with the background jobs, which hardly get any time while the phone is busy. */
        fun thread(work: Runnable) = Thread({
            Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + 5 * Process.THREAD_PRIORITY_LESS_FAVORABLE)
            work.run()
        }, "miles-recorder")
    }
}
