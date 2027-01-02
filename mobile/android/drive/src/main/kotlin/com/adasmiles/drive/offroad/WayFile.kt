package com.adasmiles.drive.offroad

import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs

/**
 * The file in which the core keeps the way of the off-road mode. It tells where the car was, so it stays only for the tour it
 * belongs to, and if the driver does not want places to be kept, only for the drive. Never in a backup.
 */
internal class WayFile(private val folder: File, private val now: () -> Long = System::currentTimeMillis) {
    private val file = File(folder, "way.bin")
    /** A drive works with it. */
    private var busy = false

    /** For the core, which goes on with an old way after a gap. `sameDrive`: the mode was only switched off for a while, or the app went down. */
    @Synchronized fun open(keepPlaces: Boolean, sameDrive: Boolean): String {
        busy = true
        // However long a drive takes, its way is never taken away in the middle.
        if (!sameDrive) forgetOld(keepPlaces)
        folder.mkdirs()
        return file.path
    }

    /** The drive is over. */
    @Synchronized fun close(keepPlaces: Boolean) {
        busy = false
        forgetOld(keepPlaces)
    }

    /** Without a drive: what nobody needs any more goes, also if the mode is never used again. */
    @Synchronized fun tidy(keepPlaces: Boolean) { if (!busy) forgetOld(keepPlaces) }

    /** The clock may have been set back in the meantime. */
    private fun forgetOld(keepPlaces: Boolean) { if (!keepPlaces || abs(now() - began()) > TOUR_MS) forget() }

    /** When the way began, as the core wrote it into its head (way_file.cpp). Not when it was written to last: every drive would make it young again. */
    private fun began(): Long = try {
        file.inputStream().use { f ->
            val head = ByteArray(BEGAN_AT + Long.SIZE_BYTES)
            if (f.read(head) < head.size || !head.decodeToString().startsWith(NAME)) 0 else ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN).getLong(BEGAN_AT)
        }
    } catch (_: IOException) { 0L }.takeIf { it > 0 } ?: file.lastModified()

    @Synchronized fun forget() { folder.listFiles()?.forEach { it.delete() } }

    private companion object {
        /** In the evening to the camp, in the morning back. */
        const val TOUR_MS = 24 * 3600_000L
        const val NAME = "MILESWAY"
        const val BEGAN_AT = 12
    }
}
