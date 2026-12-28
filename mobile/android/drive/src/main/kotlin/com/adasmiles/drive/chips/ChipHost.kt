package com.adasmiles.drive.chips

import android.content.Context
import android.os.Build
import com.adasmiles.drive.heat.Heat
import com.adasmiles.engine.Networks
import java.io.File
import java.io.IOException

/** Room for a chip that was left because the phone was hot: no brake of Android is near, and the battery is not warm either. */
internal fun roomForChips(h: Heat) = (h.status ?: 0) == 0 && (h.headroom?.takeIf { it.isFinite() } ?: 0f) < 0.8f && (h.batteryC ?: 0f) < 40f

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
