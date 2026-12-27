package com.adasmiles.drive.accident

import android.util.AtomicFile
import android.util.Log
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.OtherParty
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import java.io.File
import java.io.IOException

/**
 * One folder per report with its text and photos. They are evidence: a photo stays exactly as the camera wrote it,
 * and a damaged text never hides the photos beside it. Not part of any backup.
 */
internal class AccidentFiles(private val root: File) {
    fun all(): List<AccidentReport> = root.listFiles()?.mapNotNull(::read).orEmpty()

    private fun read(folder: File): AccidentReport? {
        val id = folder.name.toLongOrNull() ?: return null
        val text = try {
            json.decodeFromString(Stored.serializer(), String(AtomicFile(File(folder, TEXT)).readFully())).toReport(id)
        } catch (e: IOException) { damaged(e) } catch (e: IllegalArgumentException) { damaged(e) }
        val photos = folder.listFiles { f -> f.name.endsWith(PHOTO) && f.length() > 0 }.orEmpty().map { it.name }
        if (text == null && photos.isEmpty()) return null
        // The app may have been stopped between moving a photo and noting its name.
        val known = text?.photos.orEmpty().filter { it in photos }
        return (text ?: AccidentReport(id, id, "")).copy(photos = known + (photos - known.toSet()).sortedBy(::number))
    }

    private fun damaged(e: Exception): AccidentReport? { Log.e("miles", "accident report cannot be read: ${e.javaClass.simpleName}"); return null }

    /** False if it is not on the disk; what was there before is kept then. */
    fun write(r: AccidentReport): Boolean {
        val folder = folder(r.id)
        folder.mkdirs()
        val file = AtomicFile(File(folder, TEXT))
        val out = try { file.startWrite() } catch (e: IOException) { return failed(e) }
        return try {
            out.write(json.encodeToString(Stored.serializer(), Stored.of(r)).toByteArray())
            file.finishWrite(out)
            true
        } catch (e: IOException) { file.failWrite(out); failed(e) }
    }

    private fun failed(e: IOException): Boolean { Log.e("miles", "accident report not saved: ${e.javaClass.simpleName}"); return false }

    /** Takes [from] into the report. Returns its new name, or null if that failed. */
    fun take(id: Long, from: File): String? {
        val folder = folder(id)
        folder.mkdirs()
        val name = "${(folder.list().orEmpty().maxOfOrNull(::number) ?: 0) + 1}$PHOTO"
        val target = File(folder, name)
        if (from.renameTo(target)) return name
        return try { from.copyTo(target); name } catch (e: IOException) { target.delete(); failed(e); null }
    }

    fun photo(id: Long, name: String) = File(folder(id), File(name).name)

    fun isFree(id: Long) = !folder(id).exists()

    fun delete(id: Long) { folder(id).deleteRecursively() }

    private fun folder(id: Long) = File(root, "$id")
    private fun number(name: String) = name.substringBefore('.').toIntOrNull() ?: 0

    private companion object {
        const val TEXT = "report.json"
        const val PHOTO = ".jpg"
        // Files of a newer version stay readable after going back to an older one.
        val json = Json { ignoreUnknownKeys = true; coerceInputValues = true }
    }
}

/** The report as it is written. Every field has a default, so older files can always be read. */
@Serializable
private class Stored(
    val timeMillis: Long = 0, val zoneId: String = "", val lat: Double? = null, val lon: Double? = null, val place: String = "",
    val ownDriver: String = "", val ownCar: String = "", val ownPlate: String = "", val ownInsurer: String = "",
    val other: List<StoredParty> = emptyList(),
    val witnesses: String = "", val policeStation: String = "", val policeNumber: String = "", val injured: Boolean? = null,
    val whatHappened: String = "", val ownDamage: String = "", val photos: List<String> = emptyList(), val done: List<String> = emptyList(),
) {
    fun toReport(id: Long) = AccidentReport(
        id, timeMillis, zoneId, lat, lon, place, ownDriver, ownCar, ownPlate, ownInsurer,
        other.map { OtherParty(it.name, it.address, it.phone, it.plate, it.car, it.insurer, it.policyNumber) },
        witnesses, policeStation, policeNumber, injured, whatHappened, ownDamage, photos,
        AccidentStep.entries.filter { it.name in done }.toSet(),
    )

    companion object {
        fun of(r: AccidentReport) = Stored(
            r.timeMillis, r.zoneId, r.lat, r.lon, r.place, r.ownDriver, r.ownCar, r.ownPlate, r.ownInsurer,
            r.other.map { StoredParty(it.name, it.address, it.phone, it.plate, it.car, it.insurer, it.policyNumber) },
            r.witnesses, r.policeStation, r.policeNumber, r.injured, r.whatHappened, r.ownDamage, r.photos, r.done.map { it.name },
        )
    }
}

@Serializable
private class StoredParty(
    val name: String = "", val address: String = "", val phone: String = "",
    val plate: String = "", val car: String = "", val insurer: String = "", val policyNumber: String = "",
)
