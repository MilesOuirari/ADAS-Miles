package com.adasmiles.drive.offroad

/** Builds the nested boxes of an MP4 file; the length of a box is filled in when it is finished. */
internal class Boxes(room: Int = 4096) {
    private var bytes = ByteArray(room)
    var size = 0; private set

    fun raw(data: ByteArray) { need(data.size); data.copyInto(bytes, size); size += data.size }
    fun u8(v: Int) { need(1); bytes[size++] = v.toByte() }
    fun u16(v: Int) { u8(v ushr 8); u8(v) }
    fun u32(v: Int) { u16(v ushr 16); u16(v) }
    fun u32(v: Long) = u32(v.toInt())
    fun u64(v: Long) { u32((v ushr 32).toInt()); u32(v.toInt()) }
    fun name(four: String) = four.forEach { u8(it.code) }
    fun zeros(count: Int) = repeat(count) { u8(0) }

    inline fun box(name: String, inside: () -> Unit) {
        val at = size
        u32(0)
        name(name)
        inside()
        length(at)
    }
    inline fun full(name: String, version: Int = 0, flags: Int = 0, inside: () -> Unit) = box(name) { u32(version shl 24 or flags); inside() }

    fun length(at: Int) { for (i in 0..3) bytes[at + i] = ((size - at) ushr (24 - 8 * i)).toByte() }
    fun content(): ByteArray = bytes.copyOf(size)
    private fun need(more: Int) { if (size + more > bytes.size) bytes = bytes.copyOf(maxOf(bytes.size * 2, size + more)) }
}

/** A compressed picture in the file. Times in microseconds. */
internal class Sample(val size: Int, val duration: Int, val key: Boolean)

/** Pictures that lie in the file one behind the other. */
internal class Chunk(val offset: Long, val samples: List<Sample>)

/** The head of a video file: what it shows and, once the file is finished, where every picture lies. */
internal class Mp4Head(val width: Int, val height: Int, val rotation: Int, val sets: H264.Sets) {
    /** Without `chunks`: for a file that is still growing and brings the tables piece by piece. */
    fun moov(chunks: List<Chunk> = emptyList()): ByteArray = Boxes().run {
        val samples = chunks.flatMap { it.samples }
        val duration = samples.sumOf { it.duration.toLong() }
        box("moov") {
            full("mvhd") {
                u32(0); u32(0); u32(SECOND); u32(duration); u32(0x10000); u16(0x100); zeros(10)
                matrix(0); zeros(24); u32(2)
            }
            box("trak") {
                full("tkhd", flags = 3) { u32(0); u32(0); u32(1); u32(0); u32(duration); zeros(16); matrix(rotation); u32(width shl 16); u32(height shl 16) }
                box("mdia") {
                    full("mdhd") { u32(0); u32(0); u32(SECOND); u32(duration); u16(0x55C4); u16(0) }
                    full("hdlr") { u32(0); name("vide"); zeros(12); name("road"); u8(0) }
                    box("minf") {
                        full("vmhd", flags = 1) { zeros(8) }
                        box("dinf") { full("dref") { u32(1); full("url ", flags = 1) {} } }
                        box("stbl") { description(); tables(chunks, samples) }
                    }
                }
            }
            if (chunks.isEmpty()) box("mvex") { full("trex") { u32(1); u32(1); u32(0); u32(0); u32(0) } }
        }
        content()
    }

    private fun Boxes.description() = full("stsd") {
        u32(1)
        box("avc1") {
            zeros(6); u16(1); zeros(16); u16(width); u16(height); u32(0x480000); u32(0x480000); u32(0); u16(1); zeros(32); u16(24); u16(0xFFFF)
            box("avcC") {
                val profile = sets.sps[1].toInt() and 255
                u8(1); raw(sets.sps.copyOfRange(1, 4)); u8(0xFF)
                u8(0xE1); u16(sets.sps.size); raw(sets.sps)
                u8(1); u16(sets.pps.size); raw(sets.pps)
                // The higher profiles also say "4:2:0 with 8 bits", which is all that a phone is given here.
                if (profile in HIGH_PROFILES) { u8(0xFD); u8(0xF8); u8(0xF8); u8(0) }
            }
            // Camera pictures use the full range from 0 to 255; a player that does not know it shows wrong contrasts.
            box("colr") { name("nclx"); u16(5); u16(6); u16(6); u8(0x80) }
        }
    }

    private fun Boxes.tables(chunks: List<Chunk>, samples: List<Sample>) {
        full("stts") {
            val runs = ArrayList<IntArray>()
            for (s in samples) if (runs.lastOrNull()?.get(1) == s.duration) runs.last()[0]++ else runs += intArrayOf(1, s.duration)
            u32(runs.size); runs.forEach { u32(it[0]); u32(it[1]) }
        }
        if (samples.isNotEmpty()) full("stss") {
            val keys = samples.indices.filter { samples[it].key }
            u32(keys.size); keys.forEach { u32(it + 1) }
        }
        full("stsc") { u32(chunks.size); chunks.forEachIndexed { i, c -> u32(i + 1); u32(c.samples.size); u32(1) } }
        full("stsz") { u32(0); u32(samples.size); samples.forEach { u32(it.size) } }
        full("stco") { u32(chunks.size); chunks.forEach { u32(it.offset) } }
    }

    /** Tells the player how far to turn the picture clockwise. */
    private fun Boxes.matrix(degrees: Int) {
        val (a, b) = when (degrees) { 90 -> 0 to ONE; 180 -> -ONE to 0; 270 -> 0 to -ONE; else -> ONE to 0 }
        u32(a); u32(b); u32(0); u32(-b); u32(a); u32(0); u32(0); u32(0); u32(0x40000000)
    }

    companion object {
        /** Ticks per second: the times of the pictures are kept exactly. */
        const val SECOND = 1_000_000
        private const val ONE = 0x10000
        private val HIGH_PROFILES = setOf(100, 110, 122, 244)
    }
}
