package com.adasmiles.drive.offroad

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer

/** Gives a video file whose writer was killed the end it never got. Reads only files of [SegmentWriter]. */
internal object SegmentRepair {
    /** Number of pictures in the file afterwards; 0 = nothing in it that can be used. */
    fun repair(file: File): Int = try { RandomAccessFile(file, "rw").use(::repair) } catch (e: IOException) { 0 }

    private fun repair(f: RandomAccessFile): Int {
        var head: ByteArray? = null
        val chunks = ArrayList<Chunk>()
        var list: List<Sample>? = null
        var at = 0L
        var end = 0L
        while (at + 8 <= f.length()) {
            f.seek(at)
            val size = f.readInt().toLong() and 0xFFFFFFFFL
            val name = name(f.readInt())
            if (size < 8 || at + size > f.length()) break
            when (name) {
                "moov" -> {
                    val content = read(f, size)
                    // A second one, or one without pieces before it, belongs to a file that was finished.
                    if (head != null) break
                    val samples = find(content, 0, "trak", "mdia", "minf", "stbl", "stsz")
                    if (samples != null && samples.getInt(8) > 0) return samples.getInt(8)
                    head = content
                }
                "moof" -> list = samples(read(f, size))
                "mdat" -> list?.let { chunks += Chunk(at + 8, it); end = at + size; list = null }
            }
            at += size
        }
        val moov = head?.let(::headOf) ?: return 0
        if (chunks.isEmpty()) return 0
        SegmentWriter.finish(f, end, moov.moov(chunks))
        return chunks.sumOf { it.samples.size }
    }

    private fun name(n: Int) = String(CharArray(4) { ((n ushr (24 - 8 * it)) and 255).toChar() })

    private fun read(f: RandomAccessFile, size: Long): ByteArray {
        if (size > MAX_LIST) throw IOException("no list of pictures")
        return ByteArray(size.toInt() - 8).also(f::readFully)
    }

    private fun samples(moof: ByteArray): List<Sample> {
        val trun = find(moof, 0, "traf", "trun") ?: throw IOException("piece without pictures")
        return List(trun.getInt(4)) { Sample(trun.getInt(12 + 12 * it + 4), trun.getInt(12 + 12 * it), trun.getInt(12 + 12 * it + 8) == KEY) }
    }

    private fun headOf(moov: ByteArray): Mp4Head? {
        val track = find(moov, 0, "trak", "tkhd") ?: return null
        // From the matrix: see Mp4Head.
        val rotation = when (track.getInt(40) to track.getInt(44)) { (0 to ONE) -> 90; (-ONE to 0) -> 180; (0 to -ONE) -> 270; else -> 0 }
        val kinds = find(moov, 0, "trak", "mdia", "minf", "stbl", "stsd") ?: return null
        val sets = find(bytes(kinds), 8 + 8 + 78, "avcC")?.let(::bytes) ?: return null
        val spsSize = sets[7].toInt() and 255
        val spsEnd = 8 + spsSize
        val ppsSize = ((sets[spsEnd + 1].toInt() and 255) shl 8) or (sets[spsEnd + 2].toInt() and 255)
        return Mp4Head(track.getInt(76) ushr 16, track.getInt(80) ushr 16, rotation,
            H264.Sets(sets.copyOfRange(8, spsEnd), sets.copyOfRange(spsEnd + 3, spsEnd + 3 + ppsSize)))
    }

    /** Content of a box inside others, looked for from `from` on. */
    private fun find(data: ByteArray, from: Int, vararg path: String): ByteBuffer? {
        var at = from
        var end = data.size
        for ((depth, wanted) in path.withIndex()) {
            while (true) {
                if (at + 8 > end) return null
                val b = ByteBuffer.wrap(data)
                val size = b.getInt(at)
                if (size < 8 || at + size > end) return null
                if (name(b.getInt(at + 4)) == wanted) { end = at + size; at += 8; break }
                at += size
            }
            if (depth == path.lastIndex) return ByteBuffer.wrap(data, at, end - at).slice()
        }
        return null
    }

    private fun bytes(b: ByteBuffer) = ByteArray(b.remaining()).also { b.duplicate().get(it) }

    private const val ONE = 0x10000
    private const val KEY = 0x02000000
    private const val MAX_LIST = 4_000_000L
}
