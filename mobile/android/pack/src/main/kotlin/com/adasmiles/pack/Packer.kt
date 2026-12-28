package com.adasmiles.pack

import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.roundToInt

/** Makes the packs while the app is built: `Packer <folder for the app> <.tflite files>`. */
object Packer {
    /** Smaller networks stay as they are. */
    private const val WORTH_IT = 4_000_000L
    private const val LARGE = "_large"

    @JvmStatic fun main(args: Array<String>) {
        val to = File(args.first())
        to.listFiles().orEmpty().forEach { it.delete() }
        val families = args.drop(1).map(::File).sortedBy { it.name }
            .groupBy { it.name.substringBefore('.').removeSuffix(LARGE) }
        for ((name, files) in families) {
            if (files.sumOf { it.length() } < WORTH_IT) { files.forEach { it.copyTo(File(to, it.name)) }; continue }
            val pack = pack(files.associate { it.name to it.readBytes() })
            File(to, name + NetworkPack.ENDING).writeBytes(pack)
            println("$name: ${files.size} files, ${files.sumOf { it.length() } / 1000} kB -> ${pack.size / 1000} kB")
        }
    }

    private class Stored(val shape: List<Int>, val scale: FloatArray, val channelsLast: Boolean, val coarse: ByteArray) {
        var fine = ByteArray((coarse.size + 1) / 2)
        /** The floats these numbers were made of. */
        var floats: ByteArray? = null
        fun scaleOf(i: Int) = scale[if (channelsLast) i % scale.size else i / (coarse.size / scale.size)]
    }

    private class Piece(val at: Int, val length: Int, val kind: Int, val tensor: Int)

    fun pack(files: Map<String, ByteArray>): ByteArray {
        val stored = mutableListOf<Stored>()
        val pieces = mutableMapOf<String, List<Piece>>()
        // The 8-bit files first: their weights are kept as they are, those of the others are written relative to them.
        for ((name, data) in files.entries.sortedBy { ".int8." !in it.key }) {
            pieces[name] = Weights.of(data).map { w ->
                val bytes = data.copyOfRange(w.at, w.at + w.length)
                if (w.type == Weights.INT8) {
                    stored += Stored(w.shape, w.scale, w.channelsLast, bytes)
                    Piece(w.at, w.length, NetworkPack.BYTES, stored.lastIndex)
                } else Piece(w.at, w.length, NetworkPack.FLOATS, place(stored, w, bytes))
            }.sortedBy { it.at }
        }
        val pack = write(files, stored, pieces)
        // The floats come back a little changed, so the sums are those of what comes out here.
        val back = mutableMapOf<String, ByteArrayOutputStream>()
        NetworkPack.unpack(ByteBuffer.wrap(pack).order(ByteOrder.LITTLE_ENDIAN)) { name -> ByteArrayOutputStream().also { back[name] = it } }
        val sums = ByteBuffer.allocate(16 * files.size).order(ByteOrder.LITTLE_ENDIAN)
        for (name in files.keys) Sum.of(back.getValue(name).toByteArray()).let { sums.putLong(it.length).putLong(it.crc) }
        return (pack + sums.array()).also { check(files, it, stored.isNotEmpty()) }
    }

    /** Index of the stored numbers for these floats: the same floats in another file, their 8-bit form, or new ones. */
    private fun place(stored: MutableList<Stored>, w: Weights, bytes: ByteArray): Int {
        val same = stored.indexOfFirst { it.floats.contentEquals(bytes) && it.shape == w.shape }
        if (same >= 0) return same
        val b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        val x = FloatArray(bytes.size / 2) { floatOf(b.getShort(2 * it).toInt()) }
        // Half a step from rounding, and a little because the 8 bits were made from exact floats, not from those with 16 bits.
        fun fits(s: Stored) = s.floats == null && s.shape == w.shape && x.indices.all { abs(x[it] / s.scaleOf(it) - s.coarse[it]) <= 0.57f }
        val at = stored.indexOfFirst(::fits).takeIf { it >= 0 } ?: run {
            val largest = FloatArray(w.channels)
            x.forEachIndexed { i, v -> val c = w.channelOf(i, x.size); largest[c] = maxOf(largest[c], abs(v)) }
            val scale = FloatArray(w.channels) { if (largest[it] > 0) largest[it] / 127 else 1f }
            stored += Stored(w.shape, scale, w.channelsLast, ByteArray(x.size) { (x[it] / scale[w.channelOf(it, x.size)]).roundToInt().toByte() })
            stored.lastIndex
        }
        val s = stored[at]
        s.floats = bytes
        for (i in x.indices) {
            val fine = ((x[i] / s.scaleOf(i) - s.coarse[i]) * NetworkPack.FINE).roundToInt().coerceIn(-7, 7) and 15
            s.fine[i / 2] = (s.fine[i / 2].toInt() or (fine shl (if (i % 2 == 0) 0 else 4))).toByte()
        }
        return at
    }

    private fun write(files: Map<String, ByteArray>, stored: List<Stored>, pieces: Map<String, List<Piece>>): ByteArray {
        val bytes = ByteArrayOutputStream()
        val out = DataOutputStream(bytes)
        fun int(v: Int) = out.writeInt(Integer.reverseBytes(v))
        int(NetworkPack.MAGIC)
        out.writeLong(java.lang.Long.reverseBytes(files.values.sumOf { it.size.toLong() }))
        int(stored.size)
        for (s in stored) {
            int(s.coarse.size); int(s.scale.size); out.writeByte(if (s.channelsLast) 1 else 0)
            s.scale.forEach { int(it.toRawBits()) }
            out.write(s.coarse); out.write(s.fine)
        }
        int(files.size)
        for ((name, data) in files) {
            out.writeShort(java.lang.Short.reverseBytes(name.length.toShort()).toInt())
            out.write(name.encodeToByteArray())
            val list = pieces.getValue(name)
            int(2 * list.size + 1)
            var done = 0
            for (p in list) {
                out.writeByte(NetworkPack.RAW); int(p.at - done); out.write(data, done, p.at - done)
                out.writeByte(p.kind); int(p.tensor)
                done = p.at + p.length
            }
            out.writeByte(NetworkPack.RAW); int(data.size - done); out.write(data, done, data.size - done)
        }
        return bytes.toByteArray()
    }

    /** A mistake here would show up as bad detections on the road, so every pack is opened again. */
    private fun check(files: Map<String, ByteArray>, pack: ByteArray, changed: Boolean) {
        val back = mutableMapOf<String, ByteArrayOutputStream>()
        val sums = NetworkPack.unpack(pack) { name -> ByteArrayOutputStream().also { back[name] = it } }
        check(back.keys == files.keys && sums.all { (name, sum) -> sum == Sum.of(back.getValue(name).toByteArray()) }) { "files are missing" }
        for ((name, before) in files) {
            val after = back.getValue(name).toByteArray()
            if (after.contentEquals(before)) continue
            check(changed && after.size == before.size) { "$name has another size" }
            val a = ByteBuffer.wrap(after).order(ByteOrder.LITTLE_ENDIAN)
            val b = ByteBuffer.wrap(before).order(ByteOrder.LITTLE_ENDIAN)
            for (w in Weights.of(before)) {
                if (w.type == Weights.INT8) continue
                val largest = FloatArray(w.channels)
                val n = w.length / 2
                for (i in 0 until n) { val c = w.channelOf(i, n); largest[c] = maxOf(largest[c], abs(floatOf(b.getShort(w.at + 2 * i).toInt()))) }
                for (i in 0 until n) {
                    val lost = abs(floatOf(a.getShort(w.at + 2 * i).toInt()) - floatOf(b.getShort(w.at + 2 * i).toInt()))
                    check(lost <= largest[w.channelOf(i, n)] / 1000) { "$name: a weight has changed too much" }
                }
                a.position(w.at); a.put(before, w.at, w.length)
            }
            check(after.contentEquals(before)) { "$name has changed outside of its weights" }
        }
    }

    internal fun floatOf(half: Int): Float {
        val size = half and 0x7fff
        val x = if (size < 0x400) size / 16777216f else Float.fromBits((size shl 13) + 0x38000000)
        return if (half and 0x8000 != 0) -x else x
    }
}
