package com.adasmiles.drive.offroad

import com.adasmiles.contracts.OffRoadRecording
import java.io.File
import java.io.IOException
import java.time.Instant
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.time.format.DateTimeParseException
import java.util.concurrent.ConcurrentHashMap

/** One folder per recording. Knows which ones are being written, so that nobody repairs or deletes them under the recorder's hands. */
internal class RecordingFolders(
    val root: File,
    private val freeBytes: (File) -> Long = File::getUsableSpace,
    val millis: () -> Long = System::currentTimeMillis,
) {
    /** Called after the list has changed, on any thread. */
    @Volatile var onChange: () -> Unit = {}
    private val open: MutableMap<String, Recording> = ConcurrentHashMap()

    fun free(): Long { root.mkdirs(); return freeBytes(root) }

    /** A new folder named after the time in UTC. */
    fun create(recording: Recording, startMillis: Long): File {
        val name = NAME.format(Instant.ofEpochMilli(startMillis))
        // The clock may have been set back.
        val id = generateSequence(0) { it + 1 }.map { if (it == 0) name else "$name-$it" }
            .first { !File(root, it).exists() && open.putIfAbsent(it, recording) == null }
        val folder = File(root, id)
        if (!folder.mkdirs()) { open -= id; throw IOException("no folder for the recording") }
        return folder
    }

    fun ended(folder: File) { open -= folder.name; onChange() }

    /** Finished recordings, newest first. Those of a killed process are completed here. */
    @Synchronized fun list(): List<OffRoadRecording> {
        val folders = root.listFiles { f -> f.isDirectory }.orEmpty()
        folders.filter { it.name.startsWith(GONE) }.forEach { it.deleteRecursively() }
        return folders.filter { !it.name.startsWith(GONE) && it.name !in open }.mapNotNull(::look).sortedByDescending { it.timeMillis }
    }

    private fun look(folder: File): OffRoadRecording? {
        // Killed before the first line: there is nothing to keep.
        var note = RecordingNote.read(folder)
        if (note?.end == null) {
            if (RecordingRepair.isEmpty(folder)) { folder.deleteRecursively(); return null }
            note = RecordingRepair.repair(folder, note ?: unknown(folder))
        }
        return OffRoadRecording(folder.name, note.startMillis, note.seconds.toInt(), bytes(folder))
    }

    /** An empty battery can cost even the note. The numbers are still worth something. */
    private fun unknown(folder: File): RecordingNote {
        val millis = timeOf(folder.name) ?: folder.lastModified()
        val first = Table.entries.mapNotNull { NumberFile.firstTime(File(folder, it.file)) }.minOrNull() ?: 0.0
        return RecordingNote(app = "", phone = "", rotation = 0, start = Instant.ofEpochMilli(millis).toString(), startMillis = millis, t0 = first)
    }

    /** The folder of a finished recording. Everything else, such as "../trips", is refused. */
    fun find(id: String): File? = File(root, id).takeIf { id == it.name && !id.startsWith(".") && id !in open && it.isDirectory }

    /** A running one is stopped first. */
    fun delete(id: String) {
        open[id]?.let { it.stop(); it.join(WAIT_MS) }
        remove(File(root, File(id).name).takeIf { id.isNotEmpty() && !id.startsWith(".") && it.isDirectory } ?: return)
        onChange()
    }

    fun deleteAll() {
        open.values.forEach { it.stop() }
        open.values.forEach { it.join(WAIT_MS) }
        root.listFiles()?.forEach(::remove)
        onChange()
    }

    /** First out of the list, then deleted: a kill in between leaves no half recording. */
    @Synchronized private fun remove(file: File) {
        val gone = File(root, GONE + file.name)
        if (!file.renameTo(gone) || !gone.deleteRecursively()) file.deleteRecursively()
    }

    companion object {
        private const val GONE = ".gone-"
        private const val WAIT_MS = 5_000L
        private val NAME = DateTimeFormatter.ofPattern("yyyy-MM-dd_HHmmss'Z'").withZone(ZoneOffset.UTC)

        private fun timeOf(name: String): Long? =
            try { NAME.parse(name.substringBefore("Z") + "Z", Instant::from).toEpochMilli() } catch (e: DateTimeParseException) { null }

        fun bytes(folder: File) = folder.listFiles()?.sumOf { it.length() } ?: 0L
    }
}
