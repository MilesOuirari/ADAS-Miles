package com.adasmiles.pack

import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Where a .tflite file (FlatBuffers) keeps a list of weights: `length` bytes from `at`. */
internal class Weights(val at: Int, val length: Int, val type: Int, val shape: List<Int>, val scale: FloatArray) {
    /** Weights of depthwise convolutions are [1, height, width, channels], all others begin with the channels. */
    val channelsLast = shape[0] == 1
    val channels = if (channelsLast) shape.last() else shape[0]
    fun channelOf(i: Int, count: Int) = if (channelsLast) i % channels else i / (count / channels)

    companion object {
        const val FLOAT16 = 1
        const val INT8 = 9
        private const val SMALLEST = 4096

        /** All large lists with at least two axes, 16-bit floats or 8 bits with one scale per channel. */
        fun of(file: ByteArray): List<Weights> {
            val b = ByteBuffer.wrap(file).order(ByteOrder.LITTLE_ENDIAN)
            require(file.size > 8 && String(file, 4, 4, Charsets.US_ASCII) == "TFL3") { "not a .tflite file" }
            // Position of a field of a table, 0 = it has its default value. Tables, lists and texts are given by a distance.
            fun field(table: Int, number: Int): Int {
                val list = table - b.getInt(table)
                val entry = 4 + 2 * number
                val offset = if (entry < b.getShort(list)) b.getShort(list + entry).toInt() and 0xffff else 0
                return if (offset == 0) 0 else table + offset
            }
            fun follow(at: Int) = if (at == 0) 0 else at + b.getInt(at)
            fun count(list: Int) = if (list == 0) 0 else b.getInt(list)
            fun entry(list: Int, i: Int) = follow(list + 4 + 4 * i)

            val model = b.getInt(0)
            val buffers = follow(field(model, 4))
            val graphs = follow(field(model, 2))
            val found = mutableMapOf<Int, Weights>()
            for (g in 0 until count(graphs)) {
                val tensors = follow(field(entry(graphs, g), 0))
                for (t in 0 until count(tensors)) {
                    val tensor = entry(tensors, t)
                    val type = field(tensor, 1).let { if (it == 0) 0 else b.get(it).toInt() }
                    val buffer = field(tensor, 2).let { if (it == 0) 0 else b.getInt(it) }
                    // Inside of the table, or behind all tables: then position and length stand there as 64-bit numbers.
                    val place = entry(buffers, buffer)
                    val inside = follow(field(place, 0))
                    val far = field(place, 1)
                    val at = if (inside != 0) inside + 4 else if (far != 0) Math.toIntExact(b.getLong(far)) else 0
                    val length = if (inside != 0) b.getInt(inside) else field(place, 2).let { if (it == 0) 0 else Math.toIntExact(b.getLong(it)) }
                    if (type != FLOAT16 && type != INT8 || length < SMALLEST) continue
                    val sizes = follow(field(tensor, 0))
                    val shape = List(count(sizes)) { b.getInt(sizes + 4 + 4 * it) }
                    if (shape.size < 2) continue
                    val quantization = follow(field(tensor, 4))
                    val scales = if (quantization == 0) 0 else follow(field(quantization, 2))
                    val w = Weights(at, length, type, shape, FloatArray(count(scales)) { b.getFloat(scales + 4 + 4 * it) })
                    if (w.length != shape.fold(if (type == FLOAT16) 2 else 1, Int::times)) continue
                    if (type == INT8 && (w.scale.size != w.channels || w.scale.any { !(it > 0) })) continue
                    found[w.at] = w
                }
            }
            return found.values.sortedBy { it.at }
        }
    }
}
