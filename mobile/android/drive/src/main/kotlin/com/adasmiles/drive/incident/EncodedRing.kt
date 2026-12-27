package com.adasmiles.drive.incident

/** One compressed picture. */
internal class EncodedPicture(val micros: Long, val key: Boolean, val data: ByteArray)

/**
 * The last seconds of video in memory. Older pictures are forgotten in whole groups, because
 * a video can only start at a key picture. Nothing reaches the storage from here.
 */
internal class EncodedRing(private val keepMicros: Long, private val maxBytes: Int) {
    private val pictures = ArrayDeque<EncodedPicture>()
    private var bytes = 0

    fun add(p: EncodedPicture) {
        // Time running backwards means that the camera was restarted: such a video would be broken.
        if (pictures.isNotEmpty() && p.micros <= pictures.last().micros) clear()
        if (pictures.isEmpty() && !p.key) return
        pictures += p
        bytes += p.data.size
        while (true) {
            val second = (1 until pictures.size).firstOrNull { pictures[it].key } ?: break
            // Drop the oldest group only if enough remains without it.
            if (bytes <= maxBytes && p.micros - pictures[second].micros < keepMicros) break
            repeat(second) { bytes -= pictures.removeFirst().data.size }
        }
        if (bytes > maxBytes) clear()
    }

    fun clear() { pictures.clear(); bytes = 0 }
    fun content(): List<EncodedPicture> = pictures.toList()
    val size get() = bytes
}
