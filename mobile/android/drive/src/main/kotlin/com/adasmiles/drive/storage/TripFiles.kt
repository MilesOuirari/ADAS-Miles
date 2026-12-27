package com.adasmiles.drive.storage

import java.io.File

/** Recordings and videos. The folder is excluded from backups: they belong to this phone only. */
internal class TripFiles(val folder: File, private val ending: String, private val freeBytes: (File) -> Long = File::getUsableSpace) {
    /** A name that does not exist yet; the clock may have been set back. */
    fun create(millis: Long): File {
        folder.mkdirs()
        return generateSequence(0) { it + 1 }.map { File(folder, "$millis${if (it == 0) "" else "-$it"}.$ending") }.first { !it.exists() }
    }

    fun find(name: String?): File? = name?.let { File(folder, File(it).name) }?.takeIf { it.isFile && it.length() > 0 }
    fun delete(name: String?) { name?.let { File(folder, File(it).name).delete() } }

    /** Removes files no trip knows about, for example after a crash. */
    fun sweep(known: Collection<String>) {
        val names = known.toSet()
        folder.listFiles()?.forEach { if (it.name !in names) it.delete() }
    }

    fun deleteAll() { folder.listFiles()?.forEach { it.delete() } }

    /** Enough for several hours of driving. */
    val roomToStart get() = free() > START_BYTES
    /** Below this the phone itself gets into trouble: stop writing. */
    val roomToGoOn get() = free() > STOP_BYTES
    private fun free(): Long { folder.mkdirs(); return freeBytes(folder) }

    companion object {
        const val START_BYTES = 150_000_000L
        const val STOP_BYTES = 60_000_000L
    }
}
