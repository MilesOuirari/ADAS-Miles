package com.adasmiles.drive.chips

import android.content.Context
import android.os.Build
import com.adasmiles.engine.Networks
import java.io.File
import java.io.IOException

/** Tells the networks where things are on this phone. Every process does it once before it opens a network. */
internal object ChipHost {
    val threads get() = (Runtime.getRuntime().availableProcessors() / 2).coerceIn(2, 4)

    fun set(context: Context) {
        val state = File(context.noBackupFilesDir, "chips")
        try { if (!state.isDirectory && !state.mkdirs()) throw IOException("cannot make $state") } catch (_: IOException) { return }
        val app = context.packageManager.getPackageInfo(context.packageName, 0)
        // Another app or another Android can have other drivers: then everything is tried again.
        Networks.setHost(context.applicationInfo.nativeLibraryDir.orEmpty(), state.path, "${app.versionName} ${app.lastUpdateTime} ${Build.FINGERPRINT}")
    }
}
