package com.adasmiles.drive.incident

import android.content.Context
import com.adasmiles.drive.storage.IncidentDao
import com.adasmiles.drive.storage.IncidentRow
import com.adasmiles.drive.storage.SharedFiles
import com.adasmiles.drive.storage.TripFiles
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.withContext
import java.io.File

/** A saved video. Without [kept] it is deleted 14 days after it was taken. */
data class Incident(val id: Long, val timeMillis: Long, val seconds: Double, val kept: Boolean, val path: String)

/** Saved incident videos. */
class Incidents internal constructor(
    private val context: Context, private val dao: IncidentDao, private val files: TripFiles,
    private val clock: () -> Long = System::currentTimeMillis,
) {
    val all: Flow<List<Incident>> = dao.all().map { list ->
        list.map { Incident(it.id, it.timeMillis, it.seconds, it.kept, File(files.folder, it.file).path) }
    }

    suspend fun keep(id: Long, kept: Boolean) = dao.keep(id, kept)

    suspend fun delete(id: Long) {
        val row = dao.get(id) ?: return
        dao.delete(id)
        withContext(Dispatchers.IO) { files.delete(row.file) }
    }

    suspend fun deleteAll() {
        dao.deleteAll()
        withContext(Dispatchers.IO) { files.deleteAll() }
    }

    /** Address of a copy that other apps may read, or null. */
    suspend fun share(id: Long): String? {
        val file = files.find(dao.get(id)?.file) ?: return null
        return withContext(Dispatchers.IO) {
            runCatching { SharedFiles.address(context, file.copyTo(File(SharedFiles.folder(context), "Video-$id.mp4"), overwrite = true)) }.getOrNull()
        }
    }

    internal fun newFile() = files.create(clock())
    internal suspend fun add(file: File, seconds: Double) = dao.add(IncidentRow(0, clock(), file.name, seconds, kept = false))

    internal suspend fun tidy() {
        for (row in dao.oldBefore(clock() - KEEP_DAYS * 24 * 3600_000L)) delete(row.id)
        withContext(Dispatchers.IO) { files.sweep(dao.files()) }
    }

    internal companion object { const val KEEP_DAYS = 14 }
}
