package com.adasmiles.drive.accident

import android.content.Context
import android.util.Log
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentRepository
import com.adasmiles.contracts.CarProfile
import com.adasmiles.drive.R
import com.adasmiles.drive.storage.Places
import com.adasmiles.drive.storage.SharedFiles
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter

/**
 * Reports about accidents. All of them are held in memory, where changes count at once; a single job writes what is
 * new to the disk. So typing never waits for the disk, and nothing is lost when a call or the camera covers the app.
 */
internal class AccidentStore(
    private val context: Context, folder: File, private val scope: CoroutineScope,
    private val car: suspend () -> CarProfile, private val position: PositionFinder, private val places: Places,
    /** The driver wants addresses to be looked up. */
    private val savePlaces: () -> Boolean,
    private val clock: () -> Long = System::currentTimeMillis,
) : AccidentRepository {
    private val files = AccidentFiles(folder)
    private val state = MutableStateFlow<List<AccidentReport>?>(null)
    private val locatingFlow = MutableStateFlow(emptySet<Long>())
    private val unsavedFlow = MutableStateFlow(false)

    /** Guards the files and [written], what they hold. */
    private val disk = Mutex()
    private val written = HashMap<Long, AccidentReport>()
    private val changed = Channel<Unit>(Channel.CONFLATED)

    init {
        scope.launch(Dispatchers.IO) {
            val all = files.all()
            all.associateByTo(written) { it.id }
            state.value = all
            for (x in changed) {
                delay(SETTLE_MS)
                if (!write()) { delay(RETRY_MS); changed.trySend(Unit) }
            }
        }
    }

    /**
     * Work with the files, one after the other. Waits first until all reports are read, and not while it holds the
     * others up: right after the start of the app the camera may already hand over a photo.
     */
    private suspend fun <T> onDisk(work: () -> T): T = withContext(Dispatchers.IO) {
        state.filterNotNull().first()
        disk.withLock { work() }
    }

    /** Everything that is not on the disk yet. False if something could not be written. */
    private suspend fun write(): Boolean = onDisk {
        val new = state.value.orEmpty().filter { written[it.id] != it }
        val failed = new.count { r -> !files.write(r).also { if (it) written[r.id] = r } }
        unsavedFlow.value = failed > 0
        failed == 0
    }

    override val reports: Flow<List<AccidentReport>> = state.filterNotNull().map { list -> list.sortedByDescending { it.timeMillis } }
    override fun report(id: Long): Flow<AccidentReport?> = state.filterNotNull().map { list -> list.find { it.id == id } }.distinctUntilChanged()
    override val locating: StateFlow<Set<Long>> get() = locatingFlow
    override val unsaved: StateFlow<Boolean> get() = unsavedFlow

    private fun find(id: Long) = state.value?.find { it.id == id }

    override suspend fun begin(): Long {
        val now = clock()
        val own = car()
        val id = onDisk {
            val id = generateSequence(now) { it + 1 }.first { find(it) == null && files.isFree(it) }
            state.update { it.orEmpty() + AccidentReport(id, now, ZoneId.systemDefault().id, ownCar = own.name, ownPlate = own.plate) }
            id
        }
        changed.trySend(Unit)
        locate(id)
        return id
    }

    override fun update(id: Long, change: (AccidentReport) -> AccidentReport) {
        state.update { list -> list?.map { if (it.id == id) change(it) else it } }
        changed.trySend(Unit)
    }

    override fun locate(id: Long) {
        if (id in locatingFlow.value) return
        locatingFlow.update { it + id }
        scope.launch { try { lookUp(id) } finally { locatingFlow.update { it - id } } }
    }

    private suspend fun lookUp(id: Long) {
        val known = report(id).first() ?: return
        if (known.lat == null || known.lon == null) {
            val p = position.find() ?: return
            update(id) { it.copy(lat = p.lat, lon = p.lon) }
        }
        val r = find(id) ?: return
        if (r.place.isNotBlank() || !savePlaces()) return
        val name = places.name(r.lat ?: return, r.lon ?: return) ?: return
        // The driver may have typed it in the meantime.
        update(id) { if (it.place.isBlank()) it.copy(place = name) else it }
    }

    override suspend fun delete(id: Long): Unit = onDisk {
        state.update { list -> list?.filter { it.id != id } }
        written -= id
        files.delete(id)
        photoFile(id).delete()
        copies(id).deleteRecursively()
    }

    // Photos

    /** Always the same file, so there is nothing to remember while the camera is in front. */
    private fun photoFile(id: Long) = File(SharedFiles.folder(context), "accident-$id.jpg")

    override suspend fun newPhoto(id: Long): String? = onDisk {
        if (find(id) == null) null else SharedFiles.address(context, photoFile(id).also { it.delete() })
    }

    override suspend fun addPhoto(id: Long, taken: Boolean): Boolean = onDisk {
        val file = photoFile(id)
        val name = if (taken && find(id) != null && Photos.shape(file) != null) files.take(id, file) else null
        if (name != null) update(id) { it.copy(photos = it.photos + name) }
        file.delete()
        name != null
    }

    override suspend fun deletePhoto(id: Long, name: String) = onDisk {
        files.photo(id, name).delete()
        update(id) { it.copy(photos = it.photos - name) }
    }

    override fun photoPath(id: Long, name: String): String = files.photo(id, name).path

    // For other apps

    /** Every sheet made of this report, so that they can be deleted with it. */
    private fun copies(id: Long) = File(SharedFiles.folder(context), "accident-$id")

    override suspend fun export(id: Long): String? = onDisk {
        val r = find(id) ?: return@onDisk null
        try {
            val sheet = AccidentText(context).sheet(r, r.photos.map { files.photo(id, it) }, clock())
            val file = File(copies(id).apply { mkdirs() }, "${context.getString(R.string.report_file)}_${FILE_TIME.format(r.start())}.pdf")
            file.outputStream().use { AccidentPdf().write(sheet, it) }
            SharedFiles.address(context, file)
        } catch (e: Exception) {
            Log.e("miles", "export failed: ${e.javaClass.simpleName}")
            null
        }
    }

    private companion object {
        /** Several keys in a row are written together. */
        const val SETTLE_MS = 300L
        const val RETRY_MS = 5_000L
        val FILE_TIME: DateTimeFormatter = DateTimeFormatter.ofPattern("yyyy-MM-dd_HH-mm")
    }
}

/** When it happened, on the clocks at that place. */
internal fun AccidentReport.start() = Instant.ofEpochMilli(timeMillis).atZone(runCatching { ZoneId.of(zoneId) }.getOrDefault(ZoneId.systemDefault()))
