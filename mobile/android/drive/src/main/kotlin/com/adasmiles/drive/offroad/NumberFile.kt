package com.adasmiles.drive.offroad

import java.io.Closeable
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.RandomAccessFile
import kotlin.math.abs

/** The files with numbers. The first column is always the time in seconds of the elapsed clock with 6 decimals. */
internal enum class Table(val file: String, val columns: String, vararg val decimals: Int) {
    FRAMES("frames.csv", "t,exposure,readout,video,index", 6, 6, 0, 0),
    ACCEL("accel.csv", "t,x,y,z", 6, 6, 6),
    GYRO("gyro.csv", "t,x,y,z", 6, 6, 6),
    GPS("gps.csv", "t,lat,lon,speed,altitude,heading,accuracy,speed_accuracy", 8, 8, 3, 2, 5, 2, 3),
    PRESSURE("pressure.csv", "t,hpa", 4),
    SLAM("slam.csv", OffRoadRecorder.SLAM_COLUMNS, 0, 0, 4, 4, 4, 7, 7, 7, 7, 4, 4, 4, 4, 5, 5),
}

/** Collects lines and writes them together, always whole ones. */
internal class NumberFile(folder: File, private val table: Table) : Closeable {
    private val out = FileOutputStream(File(folder, table.file))
    private val text = StringBuilder()
    /** Length of the file. */
    var bytes = 0L; private set

    init { text.append(table.columns).append('\n') }

    fun add(micros: Long, values: DoubleArray) {
        text.append(micros / 1_000_000).append('.').digits(micros % 1_000_000, 6)
        for (i in values.indices) text.append(',').number(values[i], table.decimals[i])
        text.append('\n')
    }

    fun write() {
        if (text.isEmpty()) return
        val data = ByteArray(text.length) { text[it].code.toByte() }
        text.setLength(0)
        // The storage may be full in the middle of a line.
        try { out.write(data) } catch (e: IOException) { runCatching { out.channel.truncate(bytes) }; throw e }
        bytes += data.size
    }

    override fun close() = out.use { write() }

    companion object {
        private val POWERS = LongArray(10).also { it[0] = 1; for (i in 1..9) it[i] = it[i - 1] * 10 }

        /** Java's own formatting is too slow for 2000 numbers per second and writes a comma in some languages. */
        fun StringBuilder.number(v: Double, decimals: Int): StringBuilder {
            if (v.isNaN()) return append("nan")
            if (v.isInfinite()) return append(if (v < 0) "-inf" else "inf")
            if (abs(v) >= 1e9) return append(v)
            val n = Math.round(abs(v) * POWERS[decimals])
            if (v < 0 && n != 0L) append('-')
            append(n / POWERS[decimals])
            return if (decimals == 0) this else append('.').digits(n % POWERS[decimals], decimals)
        }

        private fun StringBuilder.digits(n: Long, count: Int): StringBuilder {
            for (i in count - 1 downTo 0) append('0' + (n / POWERS[i] % 10).toInt())
            return this
        }

        /** After a kill: cuts off a line without an end. Returns the time in the last line, or null without any. */
        fun repair(file: File): Double? = RandomAccessFile(file, "rw").use { f ->
            var tail = ByteArray(minOf(f.length(), TAIL).toInt())
            f.seek(f.length() - tail.size)
            f.readFully(tail)
            val end = tail.lastIndexOf('\n'.code.toByte()) + 1
            f.setLength(f.length() - tail.size + end)
            tail = tail.copyOf(end)
            String(tail, Charsets.US_ASCII).trimEnd('\n').substringAfterLast('\n').substringBefore(',').toDoubleOrNull()
        }

        fun firstTime(file: File): Double? =
            if (!file.isFile) null else file.useLines { it.drop(1).firstOrNull()?.substringBefore(',')?.toDoubleOrNull() }

        /** Longer than any line. */
        private const val TAIL = 4096L
    }
}
