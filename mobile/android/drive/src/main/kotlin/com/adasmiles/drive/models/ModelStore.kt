package com.adasmiles.drive.models

import android.content.Context
import android.util.Log
import com.adasmiles.engine.DriveNets
import com.adasmiles.pack.NetworkPack
import com.adasmiles.pack.Sum
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.nio.channels.FileChannel
import java.nio.file.StandardOpenOption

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
 * lie in packs. Every file is compared with its checksum then and with its length at every start: a damaged network
 * would see nothing, or something that is not there. A new app version does all of it again.
 */
internal class ModelStore(
    private val folder: File,
    private val version: String,
    private val names: () -> List<String>,
    private val free: (File) -> Long = File::getUsableSpace,
    private val open: (String) -> InputStream,
) {
    constructor(context: Context) : this(
        File(context.noBackupFilesDir, "models"),
        context.packageManager.getPackageInfo(context.packageName, 0).run { "$versionName $lastUpdateTime" },
        { context.assets.list("").orEmpty().filter { it.endsWith(ENDING) || it.endsWith(NetworkPack.ENDING) } },
        open = { context.assets.open(it) },
    )

    /** Networks are missing because the phone is full. They follow when [prepare] is called again and finds room. */
    @Volatile var lacksRoom = false
        private set

    /** Slow at the first start after an update: call from a background thread. */
    @Synchronized fun prepare(): ModelPaths {
        val stamp = Stamp(File(folder, "version"), version)
        if (!stamp.valid) {
            folder.deleteRecursively()
            folder.mkdirs()
        }
        var full = false
        // The small ones first: with them alone the app already warns.
        for (name in names().sortedWith(compareBy({ it.endsWith(NetworkPack.ENDING) }, { it }))) {
            if (stamp.files(name)?.all { it.length == File(folder, it.name).length() } == true) continue
            stamp.files(name)?.forEach { Log.e("miles", "models: ${it.name} is damaged"); File(folder, it.name).delete() }
            try { stamp.add(name, take(name)) } catch (e: IOException) {
                Log.e("miles", "models: $name: ${e.message}")
                stamp.remove(name)
                full = full || e is PhoneFull || e.message.orEmpty().contains("No space left")
            }
            // What was half finished would only take room.
            folder.listFiles().orEmpty().filter { it.name.endsWith(PART) }.forEach { it.delete() }
        }
        lacksRoom = full
        val there = stamp.all.map { File(folder, it.name) }.sortedBy { it.name }
        // Beside x.tflite can lie x.int8.tflite and, compiled for one chip, x.SM8750.tflite. The core finds them itself.
        val networks = there.filter { it.name.count { c -> c == '.' } == 1 }
        fun named(name: String) = networks.find { it.name == "$name$ENDING" }?.path
        return ModelPaths(
            listOfNotNull(named("yolox_nano"), named("users"), named("users_large")),
            networks.find { it.name == SIGNS }?.path.orEmpty(), networks.map { it.path },
        )
    }

    /** Takes the files out of one part of the package. A damaged one does not harm the others. */
    private fun take(name: String): List<Made> {
        val bytes = open(name).use { it.readBytes() }
        val pack = name.endsWith(NetworkPack.ENDING)
        // The large networks leave some room for the trip and for everybody else.
        val room = if (pack) NetworkPack.room(bytes) + SPARE else bytes.size.toLong()
        if (free(folder) < room) throw PhoneFull("needs $room bytes, ${free(folder)} are free")
        fun part(file: String): OutputStream = Kept(File(folder, file + PART))
        val sums = if (pack) NetworkPack.unpack(bytes, ::part) else mapOf(name to Sum.of(bytes)).also { part(name).use { it.write(bytes) } }
        for ((file, sum) in sums) {
            val part = File(folder, file + PART)
            if (Sum.of(part) != sum) throw IOException("$file was not stored as it should be")
            if (!part.renameTo(File(folder, file))) throw IOException("rename $file")
        }
        keep(folder)
        return sums.map { (file, sum) -> Made(file, sum.length) }
    }

    private class PhoneFull(message: String) : IOException(message)

    /** Lies safely on the storage once it is closed, whatever happens to the battery. */
    private class Kept(file: File) : FileOutputStream(file) {
        override fun close() {
            if (fd.valid()) fd.sync()
            super.close()
        }
    }

    private class Made(val name: String, val length: Long)

    /** What was finished: the version, then a line for every part of the package with its files and their lengths. */
    private class Stamp(private val file: File, private val version: String) {
        private val made = sortedMapOf<String, List<Made>>()
        val valid: Boolean
        val all get() = made.values.flatten()

        init {
            val lines = try { if (file.isFile) file.readLines() else emptyList() } catch (_: IOException) { emptyList() }
            valid = lines.firstOrNull() == version
            if (valid) for (line in lines.drop(1)) {
                val words = line.split('\t')
                val files = words.drop(1).chunked(2).mapNotNull { w -> w.getOrNull(1)?.toLongOrNull()?.let { Made(w[0], it) } }
                if (files.isNotEmpty() && 2 * files.size == words.size - 1) made[words[0]] = files
            }
        }

        fun files(part: String): List<Made>? = made[part]
        fun add(part: String, files: List<Made>) { made[part] = files; write() }
        fun remove(part: String) { if (made.remove(part) != null) write() }

        /** If that fails the files can be used all the same; the next start takes them out again. */
        private fun write() = try { save() } catch (e: IOException) { Log.e("miles", "models: ${e.message}"); Unit }

        private fun save() {
            val new = File(file.path + PART)
            Kept(new).use { out -> out.write((listOf(version) + made.map { (part, files) -> part + files.joinToString("") { "\t${it.name}\t${it.length}" } }).joinToString("\n").encodeToByteArray()) }
            if (!new.renameTo(file)) throw IOException("rename $new")
            keep(file.parentFile!!)
        }
    }

    private companion object {
        const val SIGNS = "signs.tflite"
        const val PART = ".part"
        const val SPARE = 50_000_000L

        /** The new names in a folder survive an empty battery too. Not every file system can do that, and then nothing is lost. */
        fun keep(folder: File) {
            try { FileChannel.open(folder.toPath(), StandardOpenOption.READ).use { it.force(true) } } catch (e: IOException) { Log.w("miles", "models: ${e.message}") }
        }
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

    /** Two looks per picture of 80 ms each and the rest of the work. */
    private const val SLOW_MS = 200f
    private const val QUICK_MS = 45f
    /**
     * `users` with 8 bits takes only a quarter longer than `yolox_nano`, finds more vehicles even with fewer pictures per second,
     * and knows traffic lights and directions. Measured up to 80 ms per look (docs/acceleration.md). The other networks of
     * a drive take time too, so what a phone needs in the trial must stay below that.
     */
    private const val LOOK_MS = 60f
}
