package com.adasmiles.drive.offroad

import com.adasmiles.drive.camera.FrameCopy
import com.adasmiles.drive.incident.EncodedPicture
import java.io.ByteArrayOutputStream

/**
 * Stands for the video chip on a desktop: real H.264 that every player can open, but with the pixels as they are. So a test can find
 * out which picture lies where. Sizes must be multiples of 16.
 */
internal class PcmEncoder(private val width: Int, private val height: Int, private val keyEvery: Int = 40) : RoadEncoder {
    /** Like a chip without room. */
    var refuses: (Int) -> Boolean = { false }
    /** Like a chip that takes a picture and never brings it out. */
    var swallows: (Int) -> Boolean = { false }
    /** Like a chip that gives back another time, off by so many microseconds. */
    var rounds: (Int) -> Long = { 0 }
    var fails: (Int) -> Boolean = { false }
    /** Runs before every picture. */
    var before: () -> Unit = {}
    /** Pictures that stay inside until the next ones come: real chips are behind too. */
    var behind = 2
    @Volatile var count = 0
    @Volatile var closed = false
    val keysAsked = ArrayList<Long>()

    private val inside = ArrayDeque<EncodedPicture>()
    private var sinceKey = 0
    private var keys = 0
    override var sets: ByteArray? = null
        private set

    override fun encode(picture: FrameCopy, key: Boolean, out: (EncodedPicture) -> Unit): Boolean {
        before()
        val n = count
        try {
            check(!closed)
            check(!fails(n)) { "chip says no" }
            if (key) keysAsked += picture.nanos / 1000
            if (refuses(n)) return false
            if (swallows(n)) return true
            val isKey = sets == null || key || sinceKey >= keyEvery
            if (sets == null) sets = description()
            sinceKey = if (isKey) 0 else sinceKey + 1
            if (isKey) keys++
            inside += EncodedPicture(picture.nanos / 1000 + rounds(n), isKey, slice(picture, isKey))
            while (inside.size > behind) out(inside.removeFirst())
            return true
        } finally { count = n + 1 }
    }

    override fun finish(out: (EncodedPicture) -> Unit) { while (inside.isNotEmpty()) out(inside.removeFirst()) }
    override fun close() { closed = true }

    private class Bits {
        private val out = ByteArrayOutputStream()
        private var now = 0
        private var used = 0
        fun bit(b: Int) { now = now shl 1 or b; if (++used == 8) { out.write(now); now = 0; used = 0 } }
        fun bits(v: Int, count: Int) { for (i in count - 1 downTo 0) bit(v ushr i and 1) }
        fun ue(v: Int) { val n = 32 - Integer.numberOfLeadingZeros(v + 1); bits(0, n - 1); bits(v + 1, n) }
        fun align() { while (used != 0) bit(0) }
        fun end() { bit(1); align() }
        fun byte(b: Byte) = out.write(b.toInt())
        fun bytes(): ByteArray = out.toByteArray()
    }

    /** A piece of the stream with its start code; three bytes that look like one get a 3 in between. */
    private fun piece(head: Int, content: ByteArray): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(byteArrayOf(0, 0, 0, 1, head.toByte()))
        var zeros = 0
        for (b in content) {
            if (zeros >= 2 && b in 0..3) { out.write(3); zeros = 0 }
            out.write(b.toInt())
            zeros = if (b.toInt() == 0) zeros + 1 else 0
        }
        return out.toByteArray()
    }

    private fun description(): ByteArray {
        val sps = Bits().apply {
            bits(66, 8); bits(0xC0, 8); bits(30, 8)
            ue(0); ue(4); ue(2); ue(1); bit(0); ue(width / 16 - 1); ue(height / 16 - 1); bit(1); bit(1); bit(0); bit(0); end()
        }
        val pps = Bits().apply { ue(0); ue(0); bit(0); bit(0); ue(0); ue(0); ue(0); bit(0); bits(0, 2); ue(0); ue(0); ue(0); bit(1); bit(0); bit(0); end() }
        return piece(0x67, sps.bytes()) + piece(0x68, pps.bytes())
    }

    private fun slice(p: FrameCopy, key: Boolean): ByteArray {
        val b = Bits()
        b.ue(0); b.ue(7); b.ue(0); b.bits(sinceKey and 255, 8)
        if (key) { b.ue(keys and 1); b.bits(0, 2) } else b.bit(0)
        b.ue(0); b.ue(1)
        for (my in 0 until height / 16) for (mx in 0 until width / 16) {
            b.ue(25)
            b.align()
            for (y in 0..15) for (x in 0..15) b.byte(p.y[(my * 16 + y) * p.yStride + mx * 16 + x])
            for (plane in listOf(p.u, p.v)) for (y in 0..7) for (x in 0..7) b.byte(plane[(my * 8 + y) * p.uvStride + (mx * 8 + x) * p.uvStep])
        }
        b.end()
        // Chips often repeat the description before a key picture.
        return if (key) description() + piece(0x65, b.bytes()) else piece(0x61, b.bytes())
    }
}
