package com.adasmiles.drive.models

import android.content.Context
import android.util.Log
import com.adasmiles.engine.DriveNets
import com.adasmiles.pack.NetworkPack
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream

private const val ENDING = ".tflite"

/** Paths of the neural networks. Empty = not there. */
internal data class ModelPaths(
    /** The networks for road users, from small and fast to large and exact. */
    val detectors: List<String>,
    val signs: String,
    /** Everything that can run on several chips. */
    val networks: List<String> = emptyList(),
) {
    fun find(name: String): String? = networks.find { File(it).name == "$name$ENDING" }

    /**
     * Path of a network that exists for two picture sizes: "users_large" or "users". All take the large size if the phone
     * does the one for road users, which is needed most often, quickly enough. `measured` = milliseconds for one pass
     * on the best chip, null = not tried yet. Null if the app has neither.
     */
    fun sized(name: String, measured: (String) -> Float?): String? {
        val judge = find("users_large") ?: find("${name}_large")
        val quick = judge != null && (measured(judge) ?: Float.MAX_VALUE) < LARGE_MS
        return find("${name}_large").takeIf { quick } ?: find(name)
    }

    /**
     * What goes along with the network for road users `users`: the large picture for the street only if that one is large
     * too, and as many looks at single road users as the phone manages beside everything else.
     */
    fun nets(users: String, signs: String, measured: (String) -> Float?): DriveNets {
        val facing = find("facing").orEmpty()
        val look = if (facing.isEmpty()) null else measured(facing)
        return DriveNets(
            users, signs, facing, (if (large(users)) find("scene_large") else null) ?: find("scene").orEmpty(),
            closerLooks = when { look == null -> 3; look < 2 -> 8; look < 4 -> 4; else -> 2 },
        )
    }

    companion object {
        private const val LARGE_MS = 12f
        private fun large(path: String) = path.endsWith("_large$ENDING")

        /**
         * `measured` for [DetectorChoice]: a network for large pictures counts as too slow earlier, because others then work with large
         * ones too, and also as long as nobody measured it: without a fast chip it takes a second for one picture.
         */
        fun time(path: String, measured: (String) -> Float?): Float? =
            if (large(path)) measured(path)?.takeIf { it < LARGE_MS } ?: Float.MAX_VALUE else measured(path)
    }
}

/**
 * The engine reads models from files, so they are taken once out of the installed package, where most of them
 * lie in packs. A new app version does it again.
 */
internal class ModelStore(
    private val folder: File,
    private val version: String,
    private val names: () -> List<String>,
    private val open: (String) -> InputStream,
) {
    constructor(context: Context) : this(
        File(context.noBackupFilesDir, "models"),
        context.packageManager.getPackageInfo(context.packageName, 0).run { "$versionName $lastUpdateTime" },
        { context.assets.list("").orEmpty().filter { it.endsWith(ENDING) || it.endsWith(NetworkPack.ENDING) } },
        { context.assets.open(it) },
    )

    /** Slow at the first start after an update: call from a background thread. */
    @Synchronized fun prepare(): ModelPaths {
        val stamp = File(folder, "version")
        try {
            // First line: version, then the name of every file.
            val made = if (stamp.isFile) stamp.readLines() else emptyList()
            if (made.firstOrNull() != version || made.drop(1).any { !File(folder, it).isFile }) {
                folder.deleteRecursively()
                folder.mkdirs()
                val files = mutableListOf(version)
                val whole = names().map { take(it, files) }.all { it }
                // Written last: after an interruption everything is done again.
                if (whole) stamp.writeText(files.joinToString("\n"))
            }
        } catch (e: IOException) { Log.e("miles", "models: ${e.message}") }
        val there = folder.listFiles().orEmpty().filter { it.name.endsWith(ENDING) }.sortedBy { it.name }
        // Beside x.tflite can lie x.int8.tflite and, compiled for one chip, x.SM8750.tflite. The core finds them itself.
        val networks = there.filter { it.name.count { c -> c == '.' } == 1 }
        fun named(name: String) = networks.find { it.name == "$name$ENDING" }?.path
        return ModelPaths(
            listOfNotNull(named("yolox_nano"), named("users"), named("users_large")),
            networks.find { it.name == SIGNS }?.path.orEmpty(), networks.map { it.path },
        )
    }

    /** Adds the names of the files that came out of this part of the package. A damaged one does not harm the others. */
    private fun take(name: String, files: MutableList<String>): Boolean = try {
        val made = mutableListOf<String>()
        fun part(file: String): OutputStream { made += file; return File(folder, "$file.part").outputStream() }
        open(name).use { from ->
            if (name.endsWith(NetworkPack.ENDING)) NetworkPack.unpack(from.readBytes(), ::part) else part(name).use { from.copyTo(it, 1 shl 16) }
        }
        for (file in made) if (!File(folder, "$file.part").renameTo(File(folder, file))) throw IOException("rename $file")
        files += made
        true
    } catch (e: IOException) { Log.e("miles", "$name: ${e.message}"); false }

    private companion object {
        const val SIGNS = "signs.tflite"
    }
}

/** Which detector suits the phone: the largest one it runs quickly enough. */
internal object DetectorChoice {
    /**
     * `last` = index used in the last drive (null = first drive), `latencyMs` = its typical time from
     * exposure to result, `tier` = tier most of that drive ran in because of heat, `measured` = time of one look for every
     * detector on its best chip, null = not tried yet.
     */
    fun next(count: Int, last: Int?, latencyMs: Float?, tier: Int, measured: List<Float?> = emptyList()): Int {
        if (count <= 1) return 0
        val times = measured.filterNotNull()
        if (times.size == count) {
            val best = times.indexOfLast { it <= LOOK_MS }.coerceAtLeast(0)
            if (last == null || last > best || latencyMs == null || !latencyMs.isFinite()) return best
            // Other work or heat can make a drive slower than the trial was.
            if (last == best) return if (tier == 0 || latencyMs > SLOW_MS) (best - 1).coerceAtLeast(0) else best
            // The better one was too much for an earlier drive, or it was not measured yet. It comes if there is time for it.
            return if (tier > 0 && latencyMs + 2 * (times[best] - times[last]) <= SLOW_MS) best else last
        }
        val most = (0 until count).lastOrNull { (measured.getOrNull(it) ?: 0f) <= LOOK_MS } ?: 0
        val from = (last ?: 1).coerceIn(0, most)
        return when {
            latencyMs == null || !latencyMs.isFinite() -> from
            latencyMs > SLOW_MS || tier == 0 -> (from - 1).coerceAtLeast(0)
            latencyMs < QUICK_MS && tier == 2 -> (from + 1).coerceAtMost(most)
            else -> from
        }
    }

    private const val SLOW_MS = 120f
    private const val QUICK_MS = 45f
    /**
     * Two looks per picture and the rest of the work then stay below [SLOW_MS]. A phone that needs longer for `users` is
     * hardly quicker with the smaller network, which knows neither traffic lights nor directions.
     */
    private const val LOOK_MS = 40f
}
