package com.adasmiles.trip

import com.adasmiles.contracts.TripPurpose
import java.time.Instant
import java.time.LocalDate
import java.time.OffsetDateTime
import java.time.ZoneOffset
import java.time.temporal.ChronoUnit
import java.util.Locale
import kotlin.math.abs

/** Everything a printed or exported logbook shows, worked out from the protected entries alone. */
data class LogbookReport(
    /** One row per trip in the order they were driven. */
    val rows: List<Row>,
    /** Entries whose content cannot be read any more. */
    val unreadable: List<LogbookEntry>,
    val totals: List<Total>,
    /** Kilometres between the trips that no entry explains. */
    val missingKm: Double,
    /** Newest entry in the report: with it a later export can be compared. */
    val last: LogbookEntry?,
) {
    data class Row(
        val number: Int,
        /** Latest version. */
        val facts: LogbookFacts, val entry: LogbookEntry,
        val recordedMillis: Long,
        /** Null if the entry was never changed. */
        val changedMillis: Long?,
        val changes: List<Change>,
        /** Odometer at the start minus odometer at the end of the trip before, if they do not fit together. */
        val gapKm: Double?,
        val notes: List<Note>,
    )

    data class Change(val writtenMillis: Long, val field: Field, val before: String, val after: String)

    enum class Field { PURPOSE, START_PLACE, DESTINATION, REASON, PARTNER, DETOUR, NOTE, START, END, ODOMETER_START, ODOMETER_END, DISTANCE, CAR }

    enum class Note {
        /** Nobody said what the trip was for. The tax office counts it as private. */
        OPEN_PURPOSE,
        NO_DESTINATION, NO_REASON, NO_PARTNER,
        /** The reason of a business trip was entered more than [DAYS_TO_EXPLAIN] days after it. */
        LATE_REASON,
        NO_ODOMETER,
        /** Kilometres before this trip are missing in the logbook. */
        KM_MISSING,
        /** The odometer is lower than at the end of the trip before. */
        KM_BACKWARDS,
        /** Written with an earlier date than the entry before: the clock was changed. */
        CLOCK_CHANGED,
        /** Does not match its own checksum. */
        DAMAGED,
    }

    data class Total(val purpose: TripPurpose, val trips: Int, val km: Double)

    val totalKm get() = totals.sumOf { it.km }

    companion object {
        /** Accepted as timely by the Federal Ministry of Finance (letter of 3 March 2022, no. 29). */
        const val DAYS_TO_EXPLAIN = 7

        /** Smaller differences come from rounding. */
        private const val ODOMETER_TOLERANCE_KM = 1.0
        private const val CLOCK_TOLERANCE_MS = 60_000L

        /** [entries] of one car, any number of versions per trip. */
        fun of(entries: List<LogbookEntry>): LogbookReport {
            val sorted = entries.sortedBy { it.sequence }
            val readable = sorted.mapNotNull { e -> e.facts?.let { e to it } }
            val clockChanged = sorted.zipWithNext().filter { (a, b) -> b.writtenMillis < a.writtenMillis - CLOCK_TOLERANCE_MS }.mapTo(HashSet()) { it.second.sequence }

            var odometer: Double? = null
            var missing = 0.0
            val rows = readable.groupBy { it.first.tripId }.values.sortedBy { it.last().second.start.toInstant() }.mapIndexed { i, versions ->
                val (entry, facts) = versions.last()
                val gap = odometer?.let { before -> facts.odometerStartKm?.minus(before) }?.takeIf { abs(it) >= ODOMETER_TOLERANCE_KM }
                if (gap != null && gap > 0) missing += gap
                facts.odometerEndKm?.let { odometer = it }
                Row(
                    i + 1, facts, entry,
                    recordedMillis = versions.first().first.writtenMillis,
                    changedMillis = entry.writtenMillis.takeIf { versions.size > 1 },
                    changes = versions.zipWithNext().flatMap { (a, b) -> changes(a.second, b.second, b.first.writtenMillis, facts.purpose) },
                    gapKm = gap,
                    notes = notes(versions, gap, versions.any { it.first.sequence in clockChanged }),
                )
            }
            val totals = TripPurpose.entries.mapNotNull { p ->
                rows.filter { it.facts.purpose == p }.takeIf { it.isNotEmpty() }?.let { r -> Total(p, r.size, r.sumOf { it.facts.distanceKm }) }
            }
            return LogbookReport(rows, sorted.filter { it.facts == null }, totals, missing, sorted.lastOrNull())
        }

        private fun notes(versions: List<Pair<LogbookEntry, LogbookFacts>>, gap: Double?, clockChanged: Boolean) = buildList {
            val now = versions.last().second
            if (now.purpose == TripPurpose.OPEN) add(Note.OPEN_PURPOSE)
            if (now.purpose == TripPurpose.BUSINESS) {
                if (now.destination.isBlank()) add(Note.NO_DESTINATION)
                if (now.business.reason.isBlank()) add(Note.NO_REASON)
                if (now.business.partner.isBlank()) add(Note.NO_PARTNER)
                val explained = versions.find { it.second.purpose == TripPurpose.BUSINESS && it.second.business.reason.isNotBlank() }
                if (explained != null && daysBetween(now.end, explained.first.writtenMillis) > DAYS_TO_EXPLAIN) add(Note.LATE_REASON)
            }
            if (now.odometerStartKm == null || now.odometerEndKm == null) add(Note.NO_ODOMETER)
            if (gap != null) add(if (gap > 0) Note.KM_MISSING else Note.KM_BACKWARDS)
            if (clockChanged) add(Note.CLOCK_CHANGED)
            if (versions.any { !Logbook.untouched(it.first) }) add(Note.DAMAGED)
        }

        private fun daysBetween(end: OffsetDateTime, millis: Long): Long {
            val written: LocalDate = Instant.ofEpochMilli(millis).atOffset(end.offset).toLocalDate()
            return ChronoUnit.DAYS.between(end.toLocalDate(), written)
        }

        private fun changes(a: LogbookFacts, b: LogbookFacts, millis: Long, purposeNow: TripPurpose): List<Change> {
            // Where somebody went privately stays private, also in the history.
            val hidden = purposeNow == TripPurpose.PRIVATE || purposeNow == TripPurpose.PRACTICE
            fun km(x: Double?) = x?.let { "%.1f".format(Locale.ROOT, it) }.orEmpty()
            fun day(t: OffsetDateTime) = t.withOffsetSameInstant(ZoneOffset.UTC).toString()
            return listOfNotNull(
                Triple(Field.PURPOSE, a.purpose.name, b.purpose.name),
                Triple(Field.START, day(a.start), day(b.start)), Triple(Field.END, day(a.end), day(b.end)),
                Triple(Field.ODOMETER_START, km(a.odometerStartKm), km(b.odometerStartKm)), Triple(Field.ODOMETER_END, km(a.odometerEndKm), km(b.odometerEndKm)),
                Triple(Field.DISTANCE, km(a.distanceKm), km(b.distanceKm)), Triple(Field.CAR, "${a.carName} ${a.plate}".trim(), "${b.carName} ${b.plate}".trim()),
                Triple(Field.START_PLACE, a.startPlace, b.startPlace).takeIf { !hidden }, Triple(Field.DESTINATION, a.destination, b.destination).takeIf { !hidden },
                Triple(Field.REASON, a.business.reason, b.business.reason).takeIf { !hidden }, Triple(Field.PARTNER, a.business.partner, b.business.partner).takeIf { !hidden },
                Triple(Field.DETOUR, a.business.detour, b.business.detour).takeIf { !hidden }, Triple(Field.NOTE, a.note, b.note).takeIf { !hidden },
            ).filter { it.second != it.third }.map { Change(millis, it.first, it.second, it.third) }
        }
    }
}
