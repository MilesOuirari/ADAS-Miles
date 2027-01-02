package com.adasmiles.drive.offroad

import org.junit.Assert.assertEquals
import org.junit.Assume.assumeTrue
import java.io.File

/** Looks at video files with ffmpeg, if this computer has it. */
internal object Video {
    private fun run(vararg command: String): Pair<Int, ByteArray> {
        val p = ProcessBuilder(*command).redirectError(ProcessBuilder.Redirect.to(File("/dev/null"))).start()
        val out = p.inputStream.readBytes()
        return p.waitFor() to out
    }

    val present by lazy { try { run("ffmpeg", "-version").first == 0 && run("ffprobe", "-version").first == 0 } catch (e: java.io.IOException) { false } }
    fun needed() = assumeTrue("no ffmpeg on this computer", present)

    private fun output(vararg command: String): ByteArray {
        val (code, out) = run(*command)
        assertEquals(command.joinToString(" "), 0, code)
        return out
    }

    /** What ffmpeg complains about while it reads the whole file. */
    fun complaints(file: File): String {
        val p = ProcessBuilder("ffmpeg", "-v", "warning", "-i", file.path, "-f", "null", "-").redirectErrorStream(true).start()
        return p.inputStream.bufferedReader().readText().also { p.waitFor() }
    }

    /** First and last pixel of every picture, as the buffer of the camera had them. */
    fun pictures(file: File, width: Int = 64, height: Int = 48): List<Pair<Byte, Byte>> {
        val raw = output("ffmpeg", "-v", "error", "-noautorotate", "-i", file.path, "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "gray", "-")
        assertEquals(0, raw.size % (width * height))
        return List(raw.size / (width * height)) { raw[it * width * height] to raw[(it + 1) * width * height - 1] }
    }

    /** Time of every picture in seconds since the first. */
    fun times(file: File) = output("ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "packet=pts_time", "-of", "csv=p=0", file.path)
        .decodeToString().lines().mapNotNull { it.trim(',', ' ').toDoubleOrNull() }

    fun entry(file: File, what: String) = output("ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", what, "-of", "csv=p=0", file.path)
        .decodeToString().trim().trimEnd(',')

    fun make(vararg arguments: String) { output("ffmpeg", "-v", "error", "-y", *arguments) }
}
