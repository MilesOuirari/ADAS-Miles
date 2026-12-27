package com.adasmiles.contracts

import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.StateFlow
import java.util.Locale
import kotlin.math.abs

/** What to do after an accident, in this order. */
enum class AccidentStep { SAFE, INJURED, POLICE, PHOTOS, OTHERS, WITNESSES, STORY, SUMMARY }

/** Somebody else in the accident, as far as known. */
data class OtherParty(
    val name: String = "", val address: String = "", val phone: String = "",
    val plate: String = "", val car: String = "", val insurer: String = "", val policyNumber: String = "",
)

/** What the driver notes after an accident. Empty text = not known yet. */
data class AccidentReport(
    val id: Long,
    val timeMillis: Long,
    val zoneId: String,
    val lat: Double? = null, val lon: Double? = null,
    val place: String = "",
    val ownDriver: String = "", val ownCar: String = "", val ownPlate: String = "", val ownInsurer: String = "",
    val other: List<OtherParty> = emptyList(),
    val witnesses: String = "",
    val policeStation: String = "", val policeNumber: String = "",
    /** null = not answered. */
    val injured: Boolean? = null,
    val whatHappened: String = "",
    val ownDamage: String = "",
    /** File names in the order in which they were taken, see [AccidentRepository.photoPath]. */
    val photos: List<String> = emptyList(),
    /** Steps the driver has finished. All others can still be done. */
    val done: Set<AccidentStep> = emptySet(),
)

/** The position as satnavs show it and as one can read it out: "N 47.72345°, E 10.31234°"; null if unknown. */
val AccidentReport.coordinates: String?
    get() {
        val a = lat ?: return null
        val o = lon ?: return null
        return String.format(Locale.ROOT, "%s %.5f°, %s %.5f°", if (a < 0) "S" else "N", abs(a), if (o < 0) "W" else "E", abs(o))
    }

/** Reports about accidents. They stay on the phone until the driver shares or deletes them. */
interface AccidentRepository {
    /** Newest first. The first list arrives when all have been read. */
    val reports: Flow<List<AccidentReport>>

    /** null if there is none with this number (any more). */
    fun report(id: Long): Flow<AccidentReport?>

    /** Reports whose position or address is being looked for at the moment. */
    val locating: StateFlow<Set<Long>>

    /** The last change is not on the disk, for example because the storage is full. It is tried again. */
    val unsaved: StateFlow<Boolean>

    /** A new report with time and car. It can be used at once; position and address follow when they are known. */
    suspend fun begin(): Long

    /**
     * Changes a report. [change] gets its newest state, so nobody overwrites what somebody else added.
     * [report] shows the result at once; it is on the disk a moment later.
     */
    fun update(id: Long, change: (AccidentReport) -> AccidentReport)

    /** Looks for position and address again if they are missing. Never replaces what is there. */
    fun locate(id: Long)

    /** With all photos. */
    suspend fun delete(id: Long)

    /** Content address where the camera app may put the next photo; null if there is no such report. */
    suspend fun newPhoto(id: Long): String?

    /**
     * Moves the photo from [newPhoto] into the report. False if there is none: not [taken], as the camera app says,
     * or no picture. Nothing is left at the address in any case. The app may have been stopped in between.
     */
    suspend fun addPhoto(id: Long, taken: Boolean): Boolean

    suspend fun deletePhoto(id: Long, name: String)

    fun photoPath(id: Long, name: String): String

    /** The report as PDF: content address for other apps, or null on error. */
    suspend fun export(id: Long): String?
}
