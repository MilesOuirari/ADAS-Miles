package com.adasmiles.drive.offroad

import com.adasmiles.drive.incident.EncodedPicture
import java.io.Closeable
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile

/**
 * One video file of about a minute. Android's own writer puts the list of pictures at the end, and a file without this end cannot be
 * opened. Here every second of video is written with its own list ("fragmented MP4"), so that a killed process costs only that
 * second. [close] adds the usual complete list and turns everything before it into plain content: then it is a common MP4 file.
 *
 * ftyp | free, becomes mdat | moov without pictures | moof + mdat, once per second ... | moov, added by [close]
 */
internal class SegmentWriter(val file: File, private val head: Mp4Head) : Closeable {
    private val out = RandomAccessFile(file, "rw")
    private val chunks = ArrayList<Chunk>()
    /** Given to [add] but not written yet. The length of a picture is known when the next one comes. */
    private val held = ArrayList<EncodedPicture>()
    private var began = 0L
    private var wholeLength = 0L

    /** Pictures that are in the file. */
    var written = 0; private set
    val bytes get() = wholeLength

    init {
        try { write(START + head.moov()) } catch (e: IOException) { out.close(); file.delete(); throw e }
    }

    fun add(p: EncodedPicture) {
        if (held.isEmpty() && written == 0) began = p.micros
        check(held.isEmpty() || p.micros > held.last().micros) { "pictures out of order" }
        held += EncodedPicture(p.micros, p.key, H264.forFile(p.data))
        if (p.micros - held.first().micros >= PIECE_US) writeHeld(held.size - 1)
    }

    /** What is held gets written, then the complete list. If this fails, everything up to the last whole second can still be opened. */
    override fun close() = out.use {
        if (held.isNotEmpty()) writeHeld(held.size)
        if (written > 0) finish(out, wholeLength, head.moov(chunks))
    }

    private fun writeHeld(count: Int) {
        val now = held.subList(0, count)
        val samples = now.mapIndexed { i, p ->
            val next = held.getOrNull(i + 1)?.micros
            Sample(p.data.size, (next?.minus(p.micros) ?: lastDuration(i)).toInt(), p.key)
        }
        val list = Boxes()
        fun table(offset: Int) = with(list) {
            box("moof") {
                full("mfhd") { u32(chunks.size + 1) }
                box("traf") {
                    full("tfhd", flags = 0x20000) { u32(1) }                            // offsets count from the moof
                    full("tfdt", version = 1) { u64(now.first().micros - began) }
                    full("trun", flags = 0x701) {
                        u32(samples.size); u32(offset)
                        for (s in samples) { u32(s.duration); u32(s.size); u32(if (s.key) KEY else NOT_KEY) }
                    }
                }
            }
        }
        val listSize = LIST_BYTES + 12 * samples.size
        val content = samples.sumOf { it.size }
        table(listSize + 8)
        check(list.size == listSize)
        with(list) { u32(8 + content); name("mdat"); now.forEach { raw(it.data) } }
        val at = wholeLength + listSize + 8
        write(list.content())
        chunks += Chunk(at, samples)
        written += count
        now.clear()
    }

    /** Nobody knows how long the last picture was seen: as long as the one before. */
    private fun lastDuration(i: Int) = if (i > 0) held[i].micros - held[i - 1].micros else 1_000_000L / 20

    /** In one go, so that hardly ever a part of it gets lost. A full storage leaves no half piece behind. */
    private fun write(data: ByteArray) {
        try { out.write(data) } catch (e: IOException) { runCatching { out.setLength(wholeLength) }; throw e }
        wholeLength += data.size
    }

    companion object {
        private const val PIECE_US = 1_000_000L
        private const val KEY = 0x02000000
        private const val NOT_KEY = 0x01010000
        /** Everything of the moof but the lines of its pictures. */
        const val LIST_BYTES = 88
        /** ftyp, then a box of eight bytes that says "nothing here" until the file is finished. */
        private val START = Boxes().apply {
            box("ftyp") { name("isom"); u32(512); name("isom"); name("iso5"); name("avc1"); name("mp41") }
            box("free") {}
        }.content()
        private val COVER_AT = START.size - 8L

        /** `end`: length of the file up to the last whole piece. */
        fun finish(out: RandomAccessFile, end: Long, moov: ByteArray) {
            out.setLength(end)
            out.seek(end)
            try { out.write(moov) } catch (e: IOException) { runCatching { out.setLength(end) }; throw e }
            // The list must be in the storage before the head says that everything else is content.
            out.fd.sync()
            out.seek(COVER_AT)
            out.write(Boxes(8).apply { u32(end - COVER_AT); name("mdat") }.content())
        }
    }
}
