package com.adasmiles.trip

import com.adasmiles.contracts.*
import java.security.MessageDigest

/** One version of one logbook entry. Entries are never changed, only followed by a newer version. */
data class LogbookEntry(
    val sequence: Long, val tripId: Long, val writtenMillis: Long,
    /** Canonical text of the trip, see [LogbookContent]. */
    val content: String, val previousHash: String, val hash: String,
)

/** What is wrong with a chain and where. */
data class ChainDamage(val kind: Kind, val sequence: Long) {
    enum class Kind {
        /** Content, trip or time of the entry differ from what was written. */
        CHANGED,
        /** The entry with this number is not there. */
        MISSING,
        /** The entry stands where another one belongs, or its number exists twice. */
        MOVED,
        /** Fits into its place but not to the entry before it: the part before was written anew. */
        DETACHED,
    }
}

/**
 * Chain of entries: each contains the hash of the one before, so changing, removing or moving an older one
 * breaks every later hash. The chain proves that nothing was changed unnoticed since the last hash that is known
 * outside of the phone, for example on an exported logbook; it cannot prove that an entry is true.
 */
object Logbook {
    fun append(last: LogbookEntry?, trip: TripRecord, car: CarProfile, nowMillis: Long): LogbookEntry {
        val sequence = (last?.sequence ?: 0) + 1
        val content = LogbookContent.write(trip, car)
        val previous = last?.hash ?: ""
        return LogbookEntry(sequence, trip.id, nowMillis, content, previous, hash(sequence, trip.id, nowMillis, content, previous))
    }

    /** Sequence number of the first damaged entry, or null if everything is intact. Wants the whole chain in its stored order. */
    fun firstDamaged(entries: List<LogbookEntry>): Long? = damage(entries).minOfOrNull { it.sequence }

    /**
     * Everything that is wrong, in the order of the entries. [known] is the last entry somebody remembers, for
     * example from an export: only with it a cut off end can be noticed.
     */
    fun damage(entries: List<LogbookEntry>, known: LogbookEntry? = null): List<ChainDamage> = buildList {
        val present = entries.mapTo(HashSet()) { it.sequence }
        var before: LogbookEntry? = null
        for (e in entries) {
            val expected = (before?.sequence ?: 0) + 1
            if (e.sequence > expected) for (n in expected until e.sequence) if (n !in present) {
                add(ChainDamage(ChainDamage.Kind.MISSING, n))
                if (n - expected >= MAX_LISTED) break
            }
            when {
                !untouched(e) -> add(ChainDamage(ChainDamage.Kind.CHANGED, e.sequence))
                e.sequence < expected || (expected until e.sequence).any { it in present } -> add(ChainDamage(ChainDamage.Kind.MOVED, e.sequence))
                e.sequence == expected && e.previousHash != (before?.hash ?: "") -> add(ChainDamage(ChainDamage.Kind.DETACHED, e.sequence))
            }
            before = e
        }
        if (known != null) {
            val same = entries.find { it.sequence == known.sequence }
            if (same == null) { if (none { it.sequence == known.sequence }) add(ChainDamage(ChainDamage.Kind.MISSING, known.sequence)) }
            else if (same.hash != known.hash && none { it.sequence == known.sequence }) add(ChainDamage(ChainDamage.Kind.CHANGED, known.sequence))
        }
    }

    /** The entry on its own still is what was written. */
    fun untouched(e: LogbookEntry) = e.hash == hash(e.sequence, e.tripId, e.writtenMillis, e.content, e.previousHash)

    /** One line per trip with its history, for spreadsheets. Pass the entries of one car. */
    fun csv(entries: List<LogbookEntry>, german: Boolean): String = LogbookCsv.write(LogbookReport.of(entries), german)

    /** Hash of `sequence, trip, time, previous hash, content`, one per line, as UTF-8. */
    private fun hash(sequence: Long, tripId: Long, writtenMillis: Long, content: String, previous: String): String =
        MessageDigest.getInstance("SHA-256").digest("$sequence\n$tripId\n$writtenMillis\n$previous\n$content".toByteArray())
            .joinToString("") { "%02x".format(it) }

    private const val MAX_LISTED = 100
}
