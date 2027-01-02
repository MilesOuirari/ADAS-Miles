package com.adasmiles.drive.offroad

import com.adasmiles.drive.camera.testFrame
import java.io.File
import kotlin.concurrent.thread

/** A phone that drives: 20 pictures, 200 samples of both motion sensors, 10 of the pressure and one GPS fix per second, in a time of its own. */
internal class FakeDrive(val root: File, steps: RecorderParts.() -> RecorderParts = { this }, freeBytes: (File) -> Long = { 50_000_000_000 }) {
    val encoders = ArrayList<PcmEncoder>()
    var make: (Int, Int) -> PcmEncoder = { w, h -> PcmEncoder(w, h) }
    @Volatile var seconds = START
    val nanos get() = Math.round(seconds * 1e9)
    val folders = RecordingFolders(root, freeBytes) { WALL + ((seconds - START) * 1000).toLong() }
    val recorder = SegmentRecorder(folders, RecorderParts(
        { w, h -> make(w, h).also { synchronized(encoders) { encoders += it } } }, { nanos }, { Thread(it, "miles-recorder") }, stepMs = 5).steps())
    /** Pictures sent so far, and what time each of them had. */
    val times = ArrayList<Long>()
    var samples = 0
    var rotation = 90
    /** Real milliseconds after every picture. */
    var pace = 0L

    fun start() {
        recorder.start(RecordingInfo("1.1.0", "Test \"phone\"", 0))
        until("the recording begins") { recorder.state.bytes > 0 }
    }

    /** Lets so much time pass. With `wait` every picture is finished before the next one comes. */
    fun run(duration: Double, wait: Boolean = true, pictures: Boolean = true, everySecond: (Int) -> Unit = {}) = repeat(Math.round(duration * 20).toInt()) {
        seconds = Math.round((seconds + 0.05) * 1000) / 1000.0
        for (i in 0..9) {
            val t = nanos + i * 5_000_000 - 50_000_000
            recorder.accel(t, samples * 1e-3f, -0.25f, -9.81f)
            recorder.gyro(t + 1_234_000, 0.001f, -samples * 1e-3f, 0f)
            samples++
        }
        if (times.size % 2 == 0) recorder.pressure(nanos, 1013.25f)
        if (Math.round(seconds * 20) % 20 == 0L) recorder.gps(nanos, 48.12345678, -11.5, 512.5f, 3.25f, Float.NaN, 4f, 0.5f)
        recorder.slam(doubleArrayOf(seconds, 2.0, 0.0, 1.0, 2.0, -0.5, 1.0, 0.0, 0.0, 0.0, 3.0, 0.0, 0.0, 0.4, 0.01, Double.POSITIVE_INFINITY))
        if (pictures) picture(wait)
        if (Math.round(seconds * 20) % 20 == 0L) everySecond((seconds - START).toInt())
    }

    private fun picture(wait: Boolean) {
        val before = done()
        // The number of the picture is written into its pixels.
        val n = times.size
        recorder.picture(testFrame(nanos = nanos, rotation = rotation, y = BASE + n % PER, corner = BASE + n / PER).let {
            com.adasmiles.drive.camera.Frame(it.nanos, it.y, it.u, it.v, it.yStride, it.uvStride, it.uvStep, it.width, it.height, it.rotation, it.lens, 8_000_000, 16_500_000)
        })
        times += nanos / 1000
        if (pace > 0) Thread.sleep(pace)
        if (wait) until("picture $n is finished") { done() > before || recorder.state.mode != com.adasmiles.contracts.RecorderMode.RUNNING }
    }

    private fun done() = synchronized(encoders) { encoders.sumOf { it.count } }

    /** Ends the recording and waits for its files. */
    fun stop(): File {
        recorder.stop()
        until("the recording has ended") { Thread.getAllStackTraces().keys.none { it.name == "miles-recorder" } }
        return root.listFiles()!!.single { !it.name.startsWith(".") }
    }

    companion object {
        const val START = 5000.0
        const val WALL = 1_780_000_000_000L
        private const val BASE = 28
        private const val PER = 200

        fun until(what: String, condition: () -> Boolean) {
            val end = System.nanoTime() + 20_000_000_000
            while (!condition()) {
                if (System.nanoTime() > end) throw AssertionError("never happened: $what")
                Thread.sleep(0, 200_000)
            }
        }

        /** Number of a picture from its first and last pixel. */
        fun number(first: Byte, last: Byte) = (first.toInt() and 255) - BASE to (last.toInt() and 255) - BASE
        fun number(n: Int) = n / PER to n % PER
    }
}

/** A process of its own that records into the folder `args[0]` until it is killed. Says after every picture how far it is. */
internal object Victim {
    @JvmStatic fun main(args: Array<String>) {
        val drive = FakeDrive(File(args[0]))
        drive.start()
        // Ends also if nobody kills it.
        thread(isDaemon = true) { Thread.sleep(100_000); Runtime.getRuntime().halt(3) }
        while (drive.seconds < FakeDrive.START + 600) {
            drive.run(0.05)
            println(drive.seconds)
            // Slower towards the end, so that it is killed soon after 90 seconds and not in a pause.
            if (drive.seconds > FakeDrive.START + 85) drive.pace = 4
        }
    }
}
