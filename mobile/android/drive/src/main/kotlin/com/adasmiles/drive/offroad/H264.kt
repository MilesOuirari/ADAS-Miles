package com.adasmiles.drive.offroad

/**
 * The video chip puts a start code (0 0 1) before every piece of its stream, an MP4 file wants the length there instead.
 * What describes the stream as a whole stands once in the head of the file.
 */
internal object H264 {
    class Sets(val sps: ByteArray, val pps: ByteArray)

    /** The description of the stream from the chip's first output; null while it is not complete. */
    fun sets(stream: ByteArray): Sets? {
        var sps: ByteArray? = null
        var pps: ByteArray? = null
        pieces(stream) { from, to ->
            when (stream[from].toInt() and 31) {
                SPS -> sps = stream.copyOfRange(from, to)
                PPS -> pps = stream.copyOfRange(from, to)
            }
        }
        return Sets(sps?.takeIf { it.size >= 4 } ?: return null, pps ?: return null)
    }

    /** One picture as it stands in the file. Some chips repeat the description before key pictures: it is left out. */
    fun forFile(picture: ByteArray): ByteArray {
        var size = 0
        pieces(picture) { from, to -> if (wanted(picture[from])) size += 4 + to - from }
        val out = ByteArray(size)
        var at = 0
        pieces(picture) { from, to ->
            if (!wanted(picture[from])) return@pieces
            val length = to - from
            for (i in 0..3) out[at++] = (length ushr (24 - 8 * i)).toByte()
            picture.copyInto(out, at, from, to)
            at += length
        }
        return out
    }

    private fun wanted(head: Byte) = (head.toInt() and 31) !in SPS..SEPARATOR

    private inline fun pieces(data: ByteArray, each: (from: Int, to: Int) -> Unit) {
        var from = -1
        var i = 0
        while (i <= data.size) {
            val code = i + 2 < data.size && data[i].toInt() == 0 && data[i + 1].toInt() == 0 && data[i + 2].toInt() == 1
            if (!code && i < data.size) { i++; continue }
            // A zero at the end belongs to the next start code: no piece ends with one.
            var to = i
            while (from in 0 until to && data[to - 1].toInt() == 0) to--
            if (from in 0 until to) each(from, to)
            if (i == data.size) return
            i += 3
            from = i
        }
    }

    private const val SPS = 7
    private const val PPS = 8
    private const val SEPARATOR = 9
}
