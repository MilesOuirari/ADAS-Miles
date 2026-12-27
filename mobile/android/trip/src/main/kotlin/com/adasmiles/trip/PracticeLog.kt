package com.adasmiles.trip

import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import java.time.DateTimeException
import java.time.Instant
import java.time.OffsetDateTime
import java.time.ZoneId
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter

/**
 * Practice drives of a learner with an accompanying person. The person is stored where business trips have their
 * partner: [com.adasmiles.contracts.BusinessDetails.partner].
 */
data class PracticeLog(val rows: List<Row>, val total: Sums, /** Per accompanying person, longest distance first. */ val byCompanion: Map<String, Sums>) {

    data class Sums(
        val drives: Int, val distanceKm: Double, val hours: Double, val nightHours: Double, val motorwayKm: Double,
        /** The phone does not know the weather: null means nobody entered it. */
        val rainHours: Double?,
    )

    data class Row(
        val tripId: Long, val start: OffsetDateTime, val end: OffsetDateTime, val companion: String,
        val startPlace: String, val endPlace: String, val sums: Sums, val note: String,
    )

    /** For driving schools and authorities; the numbers per drive, then their sum. */
    fun csv(german: Boolean): String {
        fun text(de: String, en: String) = if (german) de else en
        val date = DateTimeFormatter.ofPattern(text("dd.MM.yyyy", "yyyy-MM-dd"))
        val clock = DateTimeFormatter.ofPattern("HH:mm")
        val csv = Csv(german)
        fun numbers(s: Sums) = listOf(s.distanceKm, s.hours * 60, s.nightHours * 60, s.motorwayKm, s.rainHours?.times(60))
        csv.row(
            listOf(
                text("Datum", "Date"), text("Beginn", "Start"), text("Ende", "End"), text("Begleitperson", "Accompanying person"), text("Von", "From"), text("Nach", "To"),
                text("Strecke km", "Distance (km)"), text("Fahrzeit min", "Driving time (min)"), text("davon nachts min", "of it at night (min)"),
                text("davon Schnellstraße km", "of it fast roads (km)"), text("davon Regen min", "of it in rain (min)"), text("Notiz", "Note"),
            ),
        )
        for (r in rows) csv.row(listOf(date.format(r.start), clock.format(r.start), clock.format(r.end), r.companion, r.startPlace, r.endPlace) + numbers(r.sums) + r.note)
        csv.row(listOf(text("Summe", "Total"), null, null, null, null, null) + numbers(total) + null)
        return csv.toString()
    }

    companion object {
        /** [rainHours] by trip id, as far as the learner entered it. */
        fun of(trips: List<TripRecord>, rainHours: Map<Long, Double> = emptyMap()): PracticeLog {
            val rows = trips.filter { it.purpose == TripPurpose.PRACTICE && !it.demo }.sortedBy { it.startMillis }.map { t ->
                val zone = try { ZoneId.of(t.zoneId) } catch (_: DateTimeException) { ZoneOffset.UTC }
                val x = t.totals
                Row(
                    t.id, Instant.ofEpochMilli(t.startMillis).atZone(zone).toOffsetDateTime(), Instant.ofEpochMilli(t.endMillis).atZone(zone).toOffsetDateTime(),
                    t.business.partner.trim(), t.startPlace, t.endPlace,
                    Sums(1, x.distanceM / 1000, (x.drivingS + x.standingS) / 3600, x.nightS / 3600, x.motorwayM / 1000, rainHours[t.id]), t.note,
                )
            }
            return PracticeLog(rows, sum(rows), rows.groupBy { it.companion }.mapValues { sum(it.value) }.toList().sortedByDescending { it.second.distanceKm }.toMap())
        }

        private fun sum(rows: List<Row>) = Sums(
            rows.size, rows.sumOf { it.sums.distanceKm }, rows.sumOf { it.sums.hours }, rows.sumOf { it.sums.nightHours }, rows.sumOf { it.sums.motorwayKm },
            rows.mapNotNull { it.sums.rainHours }.takeIf { it.isNotEmpty() }?.sum(),
        )
    }
}
