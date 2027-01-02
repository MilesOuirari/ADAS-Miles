package com.adasmiles.drive.offroad

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile

/** Completes what a killed process left behind: whole lines, videos with an end, and a note that says so. */
internal object RecordingRepair {
    /** `note`: what info.json said last. Returns the new one. */
    fun repair(folder: File, note: RecordingNote): RecordingNote = try {
        val pictures = folder.listFiles { f -> f.name.endsWith(".mp4") }.orEmpty().sortedBy { it.name }.associateWith(SegmentRepair::repair)
        pictures.forEach { (file, count) -> if (count == 0) file.delete() }
        val last = Table.entries.map { File(folder, it.file) }.filter { it.isFile }.mapNotNull(NumberFile::repair).maxOrNull()
        File(folder, RecordingNote.FILE + ".new").delete()
        keepPicturesThatExist(File(folder, Table.FRAMES.file), pictures.entries.associate { RoadVideo.number(it.key.name) to it.value })
        note.copy(
            end = KILLED,
            seconds = if (note.pausing) note.seconds else note.seconds + maxOf(0.0, (last ?: note.t) - note.t),
            t = maxOf(last ?: note.t, note.t),
            videos = note.videos.mapNotNull { v -> pictures[File(folder, v.file)]?.takeIf { it > 0 }?.let { v.copy(pictures = it) } },
        ).also { it.write(folder) }
    } catch (e: IOException) { note }

    fun isEmpty(folder: File) = folder.listFiles().orEmpty().none { f ->
        if (f.name.endsWith(".mp4")) f.length() > 0
        else Table.entries.find { it.file == f.name }?.let { f.length() > it.columns.length + 1 } ?: false
    }

    /**
     * A line is written after its picture, so this finds nothing after a kill. After an empty battery the storage may have kept
     * the one and not the other.
     */
    private fun keepPicturesThatExist(frames: File, pictures: Map<Int?, Int>) {
        if (!frames.isFile) return
        var whole = 0L
        var kept = 0L
        frames.forEachLine { line ->
            whole += line.length + 1
            val cells = line.split(',')
            val index = cells.getOrNull(4)?.toIntOrNull()
            if (kept == 0L || (index != null && index < (pictures[cells[3].toIntOrNull()] ?: 0))) kept = whole
        }
        if (kept < frames.length()) RandomAccessFile(frames, "rw").use { it.setLength(kept) }
    }

    const val KILLED = "killed"
}
