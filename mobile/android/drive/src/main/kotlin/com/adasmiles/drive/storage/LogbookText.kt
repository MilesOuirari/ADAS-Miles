package com.adasmiles.drive.storage

import android.content.Context
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.drive.R
import com.adasmiles.trip.LogbookEntry
import com.adasmiles.trip.LogbookFacts
import com.adasmiles.trip.LogbookReport
import com.adasmiles.trip.LogbookReport.Field
import com.adasmiles.trip.LogbookReport.Note
import java.text.NumberFormat
import java.time.Instant
import java.time.LocalDate
import java.time.OffsetDateTime
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

/** Puts a logbook into words for the PDF, in the language of the phone. */
internal class LogbookText(private val context: Context) {
    private val german = context.resources.getBoolean(R.bool.logbook_german)
    private val locale = if (german) Locale.GERMANY else Locale.UK
    private val day = DateTimeFormatter.ofPattern(if (german) "dd.MM.yyyy" else "dd MMM yyyy", locale)
    private val time = DateTimeFormatter.ofPattern("HH:mm", locale)
    private val moment = DateTimeFormatter.ofPattern(if (german) "dd.MM.yyyy, HH:mm" else "dd MMM yyyy, HH:mm", locale)
    private val kilometres = NumberFormat.getNumberInstance(locale).apply { minimumFractionDigits = 1; maximumFractionDigits = 1 }
    private val percent = NumberFormat.getPercentInstance(locale)

    /** `entries`: of one car in the period. `damaged`: first broken entry of the whole logbook, null = intact. */
    fun sheet(entries: List<LogbookEntry>, car: CarProfile, from: LocalDate, to: LocalDate, damaged: Long?, nowMillis: Long): LogbookSheet {
        val report = LogbookReport.of(entries)
        val changed = report.rows.filter { it.changedMillis != null }
        return LogbookSheet(
            title = text(R.string.logbook_title),
            facts = listOfNotNull(
                text(R.string.logbook_car) to car.name,
                car.plate.takeIf { it.isNotBlank() }?.let { text(R.string.logbook_plate) to it },
                text(R.string.logbook_period) to "${from.format(day)} – ${to.format(day)}",
                text(R.string.logbook_created) to at(nowMillis),
            ),
            columns = listOf(
                Column(text(R.string.logbook_no), 0.5f, right = true), Column(text(R.string.logbook_date), 1.5f),
                Column(text(R.string.logbook_route), 3.3f), Column(text(R.string.logbook_odometer), 1.4f, right = true),
                Column(text(R.string.logbook_km), 0.8f, right = true), Column(text(R.string.logbook_purpose), 1.2f),
                Column(text(R.string.logbook_details), 3.2f),
            ),
            rows = report.rows.map(::row),
            emptyText = text(R.string.logbook_empty),
            sumTitle = text(R.string.logbook_totals),
            sumColumns = listOf(
                Column(text(R.string.logbook_purpose), 2f), Column(text(R.string.logbook_trips), 1f, true),
                Column(text(R.string.logbook_km), 1f, true), Column(text(R.string.logbook_share), 1f, true),
            ),
            sums = report.totals.map { sum(purpose(it.purpose), it.trips, it.km, report.totalKm) } +
                listOf(sum(text(R.string.logbook_total), report.rows.size, report.totalKm, report.totalKm)),
            remarks = listOfNotNull(
                report.missingKm.takeIf { it > 0 }?.let { text(R.string.logbook_missing_km, km(it)) },
                report.last?.let { text(R.string.logbook_last, it.sequence, it.hash) },
            ) + report.unreadable.map { text(R.string.logbook_unreadable, it.sequence) },
            historyTitle = text(R.string.logbook_history),
            historyText = text(if (changed.isEmpty()) R.string.logbook_no_history else R.string.logbook_history_about),
            history = changed.map(::history),
            check = if (damaged == null) text(R.string.logbook_intact) else text(R.string.logbook_damaged, damaged),
            intact = damaged == null,
            notice = text(R.string.logbook_notice),
            page = { i, n -> text(R.string.logbook_page, i, n) },
        )
    }

    private fun text(id: Int, vararg values: Any) = context.getString(id, *values)
    private fun at(millis: Long) = Instant.ofEpochMilli(millis).atZone(ZoneId.systemDefault()).format(moment)
    private fun km(x: Double) = kilometres.format(x)

    private fun row(r: LogbookReport.Row): List<String> {
        val f = r.facts
        val odometer = listOf(f.odometerStartKm, f.odometerEndKm)
        return listOf(
            "${r.number}",
            "${f.start.format(day)}\n${f.start.format(time)} – ${f.end.format(time)}",
            route(f),
            if (null in odometer) "–" else odometer.joinToString("\n") { km(it!!) },
            km(f.distanceKm),
            purpose(f.purpose) + if (r.changedMillis != null) "\n(${text(R.string.logbook_changed)})" else "",
            details(r).joinToString("\n"),
        )
    }

    private fun route(f: LogbookFacts): String {
        // Where a private trip went is left out on purpose, not unknown.
        if (f.purpose == TripPurpose.PRIVATE || f.purpose == TripPurpose.PRACTICE) return "–"
        val unknown = text(R.string.logbook_unknown_place)
        return "${f.startPlace.ifBlank { unknown }}\n${f.destination.ifBlank { unknown }}"
    }

    private fun details(r: LogbookReport.Row): List<String> {
        val f = r.facts
        val reason = if (f.purpose == TripPurpose.COMMUTE) text(R.string.logbook_commute) else f.business.reason
        val remarks = r.notes.filter { it != Note.NO_ODOMETER }.map { if (it == Note.KM_MISSING) text(R.string.note_km_missing, km(r.gapKm ?: 0.0)) else note(it) }
        return listOf(reason, f.business.partner, f.business.detour, f.note).filter { it.isNotBlank() } +
            if (remarks.isEmpty()) emptyList() else listOf("[${remarks.joinToString("; ")}]")
    }

    private fun sum(name: String, trips: Int, km: Double, all: Double) = listOf(name, "$trips", km(km), if (all > 0) percent.format(km / all) else "–")

    private fun history(r: LogbookReport.Row): Pair<String, List<String>> {
        fun shown(field: Field, value: String) = when {
            value.isEmpty() -> text(R.string.logbook_nothing)
            field == Field.PURPOSE -> purpose(TripPurpose.valueOf(value))
            field == Field.START || field == Field.END -> OffsetDateTime.parse(value).withOffsetSameInstant(r.facts.end.offset).format(moment)
            field == Field.DISTANCE || field == Field.ODOMETER_START || field == Field.ODOMETER_END -> km(value.toDouble())
            german -> "„$value“"
            else -> "“$value”"
        }
        val f = r.facts
        return text(R.string.logbook_history_entry, r.number, f.start.format(moment), r.entry.sequence) to
            listOf(text(R.string.logbook_first_version, at(r.recordedMillis))) +
            r.changes.groupBy { it.writtenMillis }.map { (millis, all) ->
                text(R.string.logbook_changed_on, at(millis)) + ": " +
                    all.joinToString("; ") { "${field(it.field)}: ${shown(it.field, it.before)} → ${shown(it.field, it.after)}" }
            }
    }

    private fun purpose(p: TripPurpose) = text(when (p) {
        TripPurpose.OPEN -> R.string.purpose_open
        TripPurpose.PRIVATE -> R.string.purpose_private
        TripPurpose.BUSINESS -> R.string.purpose_business
        TripPurpose.COMMUTE -> R.string.purpose_commute
        TripPurpose.PRACTICE -> R.string.purpose_practice
    })

    private fun field(f: Field) = text(when (f) {
        Field.PURPOSE -> R.string.field_purpose
        Field.START_PLACE -> R.string.field_start_place
        Field.DESTINATION -> R.string.field_destination
        Field.REASON -> R.string.field_reason
        Field.PARTNER -> R.string.field_partner
        Field.DETOUR -> R.string.field_detour
        Field.NOTE -> R.string.field_note
        Field.START -> R.string.field_start
        Field.END -> R.string.field_end
        Field.ODOMETER_START -> R.string.field_odometer_start
        Field.ODOMETER_END -> R.string.field_odometer_end
        Field.DISTANCE -> R.string.field_distance
        Field.CAR -> R.string.field_car
    })

    private fun note(n: Note) = text(when (n) {
        Note.OPEN_PURPOSE -> R.string.note_open_purpose
        Note.NO_DESTINATION -> R.string.note_no_destination
        Note.NO_REASON -> R.string.note_no_reason
        Note.NO_PARTNER -> R.string.note_no_partner
        Note.LATE_REASON -> R.string.note_late_reason
        Note.NO_ODOMETER -> R.string.note_no_odometer
        Note.KM_MISSING -> R.string.note_km_missing
        Note.KM_BACKWARDS -> R.string.note_km_backwards
        Note.CLOCK_CHANGED -> R.string.note_clock_changed
        Note.DAMAGED -> R.string.note_damaged
    })
}
