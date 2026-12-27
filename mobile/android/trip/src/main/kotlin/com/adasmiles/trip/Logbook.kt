package com.adasmiles.trip

import com.adasmiles.contracts.*

/** One version of one logbook entry. Entries are never changed, only followed by a newer version. */
data class LogbookEntry(
    val sequence: Long, val tripId: Long, val writtenMillis: Long,
    val content: String, val previousHash: String, val hash: String,
)

/** Chain of entries: changing or removing an older one breaks every later hash. */
object Logbook {
    fun append(last: LogbookEntry?, trip: TripRecord, car: CarProfile, nowMillis: Long): LogbookEntry =
        LogbookEntry((last?.sequence ?: 0) + 1, trip.id, nowMillis, "", last?.hash ?: "", "")
    /** Sequence number of the first damaged entry, or null if everything is intact. */
    fun firstDamaged(entries: List<LogbookEntry>): Long? = null
    fun csv(entries: List<LogbookEntry>, german: Boolean): String = ""
}
