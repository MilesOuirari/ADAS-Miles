package com.adasmiles.drive.comeback

import android.content.Context
import android.os.SystemClock
import android.util.Log
import java.io.File
import java.io.IOException

/**
 * A small file that stands while a drive runs and is written again every few seconds. Where it is found without a drive,
 * the process has died in the middle of one. `now`: milliseconds since the phone was switched on.
 */
internal class DriveMark(private val file: File, val now: () -> Long = SystemClock::elapsedRealtime) {
    constructor(context: Context) : this(File(context.noBackupFilesDir, "drive.mark"))

    /** A drive as its process has left it. [returns]: how often it had come back shortly before. */
    class Left(val lastMs: Long, private val begunMs: Long, private val before: Int) {
        val returns get() = if (lastMs - begunMs > CALM_MS) 0 else before
    }

    private var begun = 0L
    private var returns = 0

    /** False if there is no room for it: then a drive that is cut off leaves no trace here. */
    @Synchronized fun begin(returns: Int): Boolean {
        begun = now()
        this.returns = returns
        return write()
    }

    @Synchronized fun alive() { if (begun != 0L) write() }

    @Synchronized fun end() {
        begun = 0
        file.delete()
    }

    fun left(): Left? = try {
        val words = if (file.isFile) file.readText().split(' ').map(String::toLong) else emptyList()
        // Later than now: from before the phone was switched off.
        if (words.size == 3 && words[0] in words[1]..now()) Left(words[0], words[1], words[2].toInt()) else null
    } catch (e: IOException) { null } catch (e: NumberFormatException) { null }

    private fun write(): Boolean {
        val new = File(file.path + ".new")
        return try {
            new.writeText("${now()} $begun $returns")
            if (!new.renameTo(file)) throw IOException("rename")
            true
        } catch (e: IOException) { Log.e("miles", "drive mark: ${e.message}"); false }
    }

    private companion object {
        /** After so long without a crash the earlier ones no longer count. */
        const val CALM_MS = 10 * 60_000L
    }
}
