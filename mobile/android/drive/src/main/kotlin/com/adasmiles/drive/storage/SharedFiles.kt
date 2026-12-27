package com.adasmiles.drive.storage

import android.content.Context
import androidx.core.content.FileProvider
import java.io.File

/** Hands copies of single files to other apps. Its own class, so it never clashes with another provider. */
class SharedFiles : FileProvider() {
    internal companion object {
        fun folder(context: Context) = File(context.cacheDir, "shared").apply { mkdirs() }
        fun address(context: Context, file: File): String = getUriForFile(context, "${context.packageName}.files", file).toString()

        /** The receiving app had a day to read them. */
        fun sweep(context: Context, nowMillis: Long) {
            // A folder goes only when it is empty.
            folder(context).walkBottomUp().forEach { if (nowMillis - it.lastModified() > DAY_MS) it.delete() }
        }

        fun clear(context: Context) { folder(context).listFiles()?.forEach { it.deleteRecursively() } }

        private const val DAY_MS = 24 * 3600_000L
    }
}
