package com.adasmiles.drive.offroad

import android.content.Context
import android.util.Log
import com.adasmiles.contracts.OffRoadRecording
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException

/**
 * The recordings on the phone, once per app; [folders] is for the recorder. They stay until somebody deletes them and never leave the phone by
 * themselves. The one that is being written appears when it has ended.
 */
internal class Recordings(private val context: Context, val folders: RecordingFolders = RecordingFolders(root(context))) : RecordingStore {
    private val changes = MutableStateFlow(0)

    init { folders.onChange = { changes.update { it + 1 } } }

    override val all: Flow<List<OffRoadRecording>> = changes.map { folders.list() }.flowOn(Dispatchers.IO)

    override suspend fun delete(id: String) = withContext(Dispatchers.IO) {
        RecordingProvider.ready -= id
        folders.delete(id)
    }

    override suspend fun deleteAll() = withContext(Dispatchers.IO) {
        RecordingProvider.ready.clear()
        folders.deleteAll()
    }

    /** The zip file is made while the other app reads it, by [RecordingProvider], and takes no room here. */
    override suspend fun share(id: String): String? = withContext(Dispatchers.IO) {
        try {
            val zip = StoredZip.of(folders.find(id) ?: return@withContext null) { ensureActive() }
            RecordingProvider.ready[id] = zip
            RecordingProvider.address(context, id)
        } catch (e: IOException) {
            Log.e("miles", "share recording: $e")
            null
        }
    }

    companion object {
        fun root(context: Context) = File(context.noBackupFilesDir, "offroad")
    }
}
