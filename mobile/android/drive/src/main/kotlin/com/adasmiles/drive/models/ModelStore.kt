package com.adasmiles.drive.models

import android.content.Context
import android.util.Log
import java.io.File
import java.io.IOException

/** Paths of the neural networks. Empty = not there. */
internal data class ModelPaths(
    /** From small and fast to large and exact. */
    val detectors: List<String>,
    val signs: String,
)

/**
 * The engine reads models from files, so they are copied once out of the installed package.
 * A new app version copies them again.
 */
internal class ModelStore(
    private val folder: File,
    private val version: String,
    private val names: () -> List<String>,
    private val open: (String) -> java.io.InputStream,
) {
    constructor(context: Context) : this(
        File(context.noBackupFilesDir, "models"),
        context.packageManager.getPackageInfo(context.packageName, 0).run { "$versionName $lastUpdateTime" },
        { context.assets.list("").orEmpty().filter { it.endsWith(ENDING) } },
        { context.assets.open(it) },
    )

    /** Slow at the first start after an update: call from a background thread. */
    @Synchronized fun prepare(): ModelPaths {
        val wanted = names()
        val stamp = File(folder, "version")
        try {
            if (!stamp.isFile || stamp.readText() != version || wanted.any { !File(folder, it).isFile }) {
                folder.deleteRecursively()
                folder.mkdirs()
                for (name in wanted) {
                    val part = File(folder, "$name.part")
                    open(name).use { from -> part.outputStream().use { from.copyTo(it, 1 shl 16) } }
                    if (!part.renameTo(File(folder, name))) throw IOException("rename $name")
                }
                // Written last: after an interruption everything is copied again.
                stamp.writeText(version)
            }
        } catch (e: IOException) { Log.e("miles", "models: ${e.message}") }
        val there = wanted.map { File(folder, it) }.filter { it.isFile }
        val (signs, detectors) = there.partition { "sign" in it.name }
        return ModelPaths(detectors.sortedBy { it.length() }.map { it.path }, signs.firstOrNull()?.path.orEmpty())
    }

    companion object { const val ENDING = ".onnx" }
}

/** Which detector suits the phone: the largest one it runs quickly enough. */
internal object DetectorChoice {
    /**
     * `last` = index used in the last drive (null = first drive), `latencyMs` = its typical time from
     * exposure to result, `tier` = tier most of that drive ran in.
     */
    fun next(count: Int, last: Int?, latencyMs: Float?, tier: Int): Int {
        if (count <= 1) return 0
        val from = (last ?: 1).coerceIn(0, count - 1)
        return when {
            latencyMs == null || !latencyMs.isFinite() -> from
            latencyMs > SLOW_MS || tier == 0 -> (from - 1).coerceAtLeast(0)
            latencyMs < QUICK_MS && tier == 2 -> (from + 1).coerceAtMost(count - 1)
            else -> from
        }
    }

    private const val SLOW_MS = 120f
    private const val QUICK_MS = 45f
}
