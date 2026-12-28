package com.adasmiles.pack

import java.io.File
import java.io.IOException
import java.io.OutputStream
import java.nio.BufferUnderflowException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

/** Length and checksum of a file, to see whether it lies on the storage as it was meant. */
data class Sum(val length: Long, val crc: Long) {
    companion object {
        fun of(bytes: ByteArray) = Sum(bytes.size.toLong(), CRC32().apply { update(bytes) }.value)
        fun of(file: File): Sum = file.inputStream().use { from ->
            val crc = CRC32()
            val buffer = ByteArray(1 shl 16)
            var length = 0L
            while (true) {
                val n = from.read(buffer)
                if (n < 0) break
                crc.update(buffer, 0, n)
                length += n
            }
            Sum(length, crc.value)
        }
    }
}

/**
 * Several files of one neural network in a third of their size. The files (16-bit floats, 8 bits, another picture size)
 * hold the same weights, so these are stored once: 8 bits, the same as in the 8-bit file, and 4 more bits for the floats.
 * Everything else, and all of the 8-bit file, comes back byte by byte. The app unpacks once after the installation.
 *
 *     int MAGIC, long length of all files, int tensors, { int count, int channels, byte channelsLast, float scale[channels], byte coarse[count], byte fine[(count + 1) / 2] }
 *     int files, { short length, name, int pieces, { byte kind, int length, bytes | byte kind, int tensor } }
 *     { long length, long crc } for every file as it comes out
 */
object NetworkPack {
    const val ENDING = ".pack"
    internal const val MAGIC = 0x324b504d
    internal const val RAW = 0
    internal const val BYTES = 1
    internal const val FLOATS = 2
    /** Steps of the 4 bits (-7 to 7) inside one step of the 8 bits: they reach a little further than half a step. */
    internal const val FINE = 13

    private class Tensor(val coarse: Int, val fine: Int, val count: Int, val channelsLast: Boolean, val scale: FloatArray)

    /** Bytes that all files of the pack need. */
    @Throws(IOException::class)
    fun room(pack: ByteArray): Long = reading {
        val b = ByteBuffer.wrap(pack).order(ByteOrder.LITTLE_ENDIAN)
        if (b.getInt() != MAGIC) throw IOException("not a pack of networks")
        b.getLong()
    }

    /** Writes every file of the pack to the stream that `open` gives for its name. Returns what each one must be afterwards. */
    @Throws(IOException::class)
    fun unpack(pack: ByteArray, open: (String) -> OutputStream): Map<String, Sum> = reading {
        val b = ByteBuffer.wrap(pack).order(ByteOrder.LITTLE_ENDIAN)
        unpack(b, open).associateWith { Sum(b.getLong(), b.getLong()) }
    }

    private inline fun <T> reading(work: () -> T): T = try { work() }
        catch (e: BufferUnderflowException) { throw IOException("the pack ends too early", e) }
        catch (e: IndexOutOfBoundsException) { throw IOException("the pack is damaged", e) }
        catch (e: IllegalArgumentException) { throw IOException("the pack is damaged", e) }

    /** Everything but the sums. The names of the files. */
    internal fun unpack(b: ByteBuffer, open: (String) -> OutputStream): List<String> {
        val pack = b.array()
        if (b.getInt() != MAGIC) throw IOException("not a pack of networks")
        b.getLong()
        val tensors = List(b.size(pack.size)) { tensor(b) }
        return List(b.size(pack.size)) {
            val name = ByteArray(b.getShort().toInt() and 0xffff).also(b::get).decodeToString()
            if (!name.all { it.isLetterOrDigit() || it in "._-" }) throw IOException("strange name in the pack")
            open(name).use { out ->
                repeat(b.size(pack.size)) {
                    when (b.get().toInt()) {
                        RAW -> { val n = b.size(b.remaining()); out.write(pack, b.position(), n); b.position(b.position() + n) }
                        BYTES -> tensors[b.getInt()].let { t -> out.write(pack, t.coarse, t.count) }
                        FLOATS -> out.write(floats(pack, tensors[b.getInt()]))
                        else -> throw IOException("the pack is damaged")
                    }
                }
            }
            name
        }
    }

    private fun ByteBuffer.size(most: Int): Int = getInt().also { if (it !in 0..most) throw IOException("the pack is damaged") }

    private fun tensor(b: ByteBuffer): Tensor {
        val count = b.size(b.remaining())
        val channels = b.size(count)
        if (channels == 0 || count % channels != 0) throw IOException("the pack is damaged")
        val last = b.get().toInt() != 0
        val scale = FloatArray(channels) { b.getFloat() }
        val coarse = b.position()
        val fine = coarse + count
        b.position(fine + (count + 1) / 2)
        return Tensor(coarse, fine, count, last, scale)
    }

    private fun floats(pack: ByteArray, t: Tensor): ByteArray {
        val out = ByteArray(2 * t.count)
        val each = t.count / t.scale.size
        for (i in 0 until t.count) {
            val scale = t.scale[if (t.channelsLast) i % t.scale.size else i / each]
            val two = pack[t.fine + i / 2].toInt()
            val fine = if (i % 2 == 0) (two shl 28) shr 28 else two shr 4
            val h = halfOf(scale * (pack[t.coarse + i] + fine.toFloat() / FINE))
            out[2 * i] = h.toByte()
            out[2 * i + 1] = (h shr 8).toByte()
        }
        return out
    }

    /** Nearest 16-bit float, ties to even. Written out because Android has it since version 15 only. */
    internal fun halfOf(x: Float): Int {
        val bits = x.toRawBits()
        val sign = (bits ushr 16) and 0x8000
        val size = bits and 0x7fffffff
        if (size >= 0x477ff000) return sign or 0x7c00                                    // too large
        if (size < 0x38800000) return sign or Math.rint(Math.abs(x) * 16777216.0).toInt()      // smaller than the smallest exponent
        val cut = size - 0x38000000
        val half = cut ushr 13
        val rest = cut and 0x1fff
        return sign or if (rest > 0x1000 || rest == 0x1000 && half and 1 == 1) half + 1 else half
    }
}
