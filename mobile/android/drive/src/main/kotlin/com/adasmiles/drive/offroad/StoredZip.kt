package com.adasmiles.drive.offroad

import java.io.Closeable
import java.io.File
import java.io.IOException
import java.io.OutputStream
import java.io.RandomAccessFile
import java.time.Instant
import java.time.ZoneOffset
import java.util.zip.CRC32

/**
 * A zip file that exists only as a plan: the heads and the list at the end are in memory, the contents stay where they are. Nothing is
 * packed smaller (video cannot be), so every byte has a known place and can be read in any order. A recording of 8 GB needs no second 8 GB.
 */
internal class StoredZip private constructor(private val parts: List<Part>, val size: Long) {
    /** Either bytes or a whole file. */
    private class Part(val at: Long, val length: Long, val bytes: ByteArray?, val file: File?)

    /** For one reader at a time. */
    fun open() = Reader()

    inner class Reader : Closeable {
        private var file: RandomAccessFile? = null
        private var of: Part? = null

        /** Number of bytes read: less than `count` only at the end. */
        fun read(at: Long, into: ByteArray, count: Int): Int {
            var i = parts.binarySearch { if (it.at + it.length <= at) -1 else if (it.at > at) 1 else 0 }
            if (i < 0) return 0
            var done = 0
            while (done < count && i < parts.size) {
                val p = parts[i++]
                val from = at + done - p.at
                val n = minOf(p.length - from, (count - done).toLong()).toInt()
                if (p.bytes != null) p.bytes.copyInto(into, done, from.toInt(), from.toInt() + n)
                else open(p).run { seek(from); readFully(into, done, n) }
                done += n
            }
            return done
        }

        private fun open(p: Part): RandomAccessFile {
            file?.takeIf { of === p }?.let { return it }
            close()
            return RandomAccessFile(p.file!!, "r").also { file = it; of = p }
        }

        override fun close() { file?.close(); file = null; of = null }
    }

    fun writeTo(out: OutputStream) = open().use { r ->
        val piece = ByteArray(256 * 1024)
        var at = 0L
        while (true) {
            val n = r.read(at, piece, piece.size)
            if (n == 0) break
            out.write(piece, 0, n)
            at += n
        }
    }

    internal class Entry(val name: String, val file: File, val size: Long, val sum: Long, val millis: Long)

    companion object {
        private const val LIMIT = 0xFFFFFFFFL

        /** Reads every file once for its check sum: some seconds for several GB. `goOn` is asked before every file and may throw. */
        fun of(folder: File, goOn: () -> Unit = {}): StoredZip = plan(folder.listFiles().orEmpty().filter { it.isFile }.sortedBy { it.name }.map {
            goOn()
            Entry("${folder.name}/${it.name}", it, it.length(), sum(it), it.lastModified())
        })

        private fun sum(file: File): Long {
            val crc = CRC32()
            val piece = ByteArray(1 shl 18)
            file.inputStream().use { s -> while (true) { val n = s.read(piece); if (n < 0) break; crc.update(piece, 0, n) } }
            return crc.value
        }

        fun plan(entries: List<Entry>): StoredZip {
            val parts = ArrayList<Part>()
            var at = 0L
            fun add(bytes: ByteArray) { parts += Part(at, bytes.size.toLong(), bytes, null); at += bytes.size }
            val starts = LongArray(entries.size)
            entries.forEachIndexed { i, e ->
                if (e.size >= LIMIT) throw IOException("${e.name} is too large")
                starts[i] = at
                add(Little().apply { int(0x04034b50); common(e, 20); short(0); raw(e.name) }.bytes())
                if (e.size > 0) { parts += Part(at, e.size, null, e.file); at += e.size }
            }
            val list = at
            add(Little().apply {
                entries.forEachIndexed { i, e ->
                    // Places behind 4 GB do not fit into the old form: they follow in an addition.
                    val far = starts[i] >= LIMIT
                    int(0x02014b50); short(if (far) 45 else 20); common(e, if (far) 45 else 20)
                    short(if (far) 12 else 0); short(0); short(0); short(0); int(0); int(if (far) LIMIT else starts[i])
                    raw(e.name)
                    if (far) { short(1); short(8); long(starts[i]) }
                }
            }.bytes())
            val end = at
            add(Little().apply {
                val far = list >= LIMIT
                if (far) {
                    int(0x06064b50); long(44); short(45); short(45); int(0); int(0)
                    long(entries.size.toLong()); long(entries.size.toLong()); long(end - list); long(list)
                    int(0x07064b50); int(0); long(end); int(1)
                }
                int(0x06054b50); short(0); short(0); short(entries.size); short(entries.size); int(end - list); int(if (far) LIMIT else list); short(0)
            }.bytes())
            return StoredZip(parts, at)
        }

        /** The part that head and list have in common. */
        private fun Little.common(e: Entry, version: Int) {
            val t = Instant.ofEpochMilli(e.millis).atOffset(ZoneOffset.UTC)
            short(version); short(0); short(0)
            short(t.hour shl 11 or (t.minute shl 5) or t.second / 2)
            short((t.year - 1980).coerceIn(0, 127) shl 9 or (t.monthValue shl 5) or t.dayOfMonth)
            int(e.sum); int(e.size); int(e.size); short(e.name.length)
        }
    }

    /** Numbers in a zip file begin with the lowest byte. */
    private class Little {
        private val out = java.io.ByteArrayOutputStream()
        fun short(v: Int) { out.write(v); out.write(v ushr 8) }
        fun int(v: Int) { short(v); short(v ushr 16) }
        fun int(v: Long) = int(v.toInt())
        fun long(v: Long) { int(v); int(v ushr 32) }
        fun raw(text: String) = text.forEach { out.write(it.code) }
        fun bytes(): ByteArray = out.toByteArray()
    }
}
