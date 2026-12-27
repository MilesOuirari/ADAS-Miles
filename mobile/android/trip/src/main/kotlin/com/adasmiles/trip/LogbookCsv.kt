package com.adasmiles.trip

import com.adasmiles.contracts.TripPurpose
import com.adasmiles.trip.LogbookReport.Field
import com.adasmiles.trip.LogbookReport.Note
import java.time.Instant
import java.time.OffsetDateTime
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter

/** The logbook as one flat table. A file outside of the app cannot use its text resources, hence both languages here. */
internal object LogbookCsv {
    fun write(report: LogbookReport, german: Boolean): String {
        fun text(de: String, en: String) = if (german) de else en
        val date = DateTimeFormatter.ofPattern(text("dd.MM.yyyy", "yyyy-MM-dd"))
        val clock = DateTimeFormatter.ofPattern("HH:mm")
        val moment = DateTimeFormatter.ofPattern(text("dd.MM.yyyy HH:mm", "yyyy-MM-dd HH:mm"))
        val csv = Csv(german)
        csv.row(
            listOf(
                text("Nr.", "No."), text("Datum Beginn", "Start date"), text("Uhrzeit Beginn", "Start time"),
                text("Datum Ende", "End date"), text("Uhrzeit Ende", "End time"),
                text("Kilometerstand Beginn", "Odometer start (km)"), text("Kilometerstand Ende", "Odometer end (km)"), text("Strecke km", "Distance (km)"),
                text("Art der Fahrt", "Type of trip"), text("Startort", "From"), text("Reiseziel", "Destination"),
                text("Reisezweck", "Purpose"), text("Geschäftspartner", "Business partner"), text("Umweg / Route", "Detour / route"), text("Notiz", "Note"),
                text("Nicht erfasste km davor", "Unrecorded km before"), text("Erfasst am", "Recorded"), text("Geändert am", "Last changed"),
                text("Änderungen", "Changes"), text("Hinweise", "Remarks"), text("Fahrzeug", "Car"), text("Kennzeichen", "Number plate"),
                text("Eintrag Nr.", "Entry no."), text("Prüfsumme", "Checksum"),
            ),
        )
        for (r in report.rows) {
            val f = r.facts
            fun at(millis: Long) = moment.format(Instant.ofEpochMilli(millis).atOffset(f.end.offset))
            fun shown(field: Field, value: String) = when {
                value.isEmpty() -> text("leer", "empty")
                field == Field.PURPOSE -> purpose(TripPurpose.valueOf(value), german)
                field == Field.START || field == Field.END -> moment.format(OffsetDateTime.parse(value).withOffsetSameInstant(f.end.offset))
                german && (field == Field.ODOMETER_START || field == Field.ODOMETER_END || field == Field.DISTANCE) -> value.replace('.', ',')
                else -> "\"$value\""
            }
            csv.row(
                listOf(
                    r.number, date.format(f.start), clock.format(f.start), date.format(f.end), clock.format(f.end),
                    f.odometerStartKm, f.odometerEndKm, f.distanceKm,
                    purpose(f.purpose, german), f.startPlace, f.destination, reason(f, german), f.business.partner, f.business.detour, f.note,
                    r.gapKm, at(r.recordedMillis), r.changedMillis?.let(::at),
                    r.changes.joinToString("; ") { c -> "${at(c.writtenMillis)} ${field(c.field, german)}: ${shown(c.field, c.before)} -> ${shown(c.field, c.after)}" },
                    r.notes.joinToString("; ") { note(it, german) }, f.carName, f.plate, r.entry.sequence, r.entry.hash,
                ),
            )
        }
        for (e in report.unreadable) csv.row(
            listOf(null, null, null, null, null, null, null, null, null, null, null, null, null, null, null, null,
                moment.format(Instant.ofEpochMilli(e.writtenMillis).atOffset(ZoneOffset.UTC)), null, null, note(Note.DAMAGED, german), null, null, e.sequence, e.hash),
        )
        return csv.toString()
    }

    private fun reason(f: LogbookFacts, german: Boolean) = when {
        f.purpose != TripPurpose.COMMUTE -> f.business.reason
        german -> "Wohnung - erste Tätigkeitsstätte"
        else -> "Home - place of work"
    }

    private fun purpose(p: TripPurpose, german: Boolean) = when (p) {
        TripPurpose.OPEN -> if (german) "nicht zugeordnet" else "not assigned"
        TripPurpose.PRIVATE -> if (german) "privat" else "private"
        TripPurpose.BUSINESS -> if (german) "geschäftlich" else "business"
        TripPurpose.COMMUTE -> if (german) "Arbeitsweg" else "commute"
        TripPurpose.PRACTICE -> if (german) "privat (Übungsfahrt)" else "private (practice drive)"
    }

    private fun field(f: Field, german: Boolean) = when (f) {
        Field.PURPOSE -> if (german) "Art" else "type"
        Field.START_PLACE -> if (german) "Startort" else "from"
        Field.DESTINATION -> if (german) "Reiseziel" else "destination"
        Field.REASON -> if (german) "Reisezweck" else "purpose"
        Field.PARTNER -> if (german) "Geschäftspartner" else "business partner"
        Field.DETOUR -> if (german) "Umweg" else "detour"
        Field.NOTE -> if (german) "Notiz" else "note"
        Field.START -> if (german) "Beginn" else "start"
        Field.END -> if (german) "Ende" else "end"
        Field.ODOMETER_START -> if (german) "Kilometerstand Beginn" else "odometer start"
        Field.ODOMETER_END -> if (german) "Kilometerstand Ende" else "odometer end"
        Field.DISTANCE -> if (german) "Strecke" else "distance"
        Field.CAR -> if (german) "Fahrzeug" else "car"
    }

    private fun note(n: Note, german: Boolean) = when (n) {
        Note.OPEN_PURPOSE -> if (german) "nicht zugeordnet, gilt als privat" else "not assigned, counts as private"
        Note.NO_DESTINATION -> if (german) "Reiseziel fehlt" else "destination missing"
        Note.NO_REASON -> if (german) "Reisezweck fehlt" else "purpose missing"
        Note.NO_PARTNER -> if (german) "kein Geschäftspartner angegeben" else "no business partner given"
        Note.LATE_REASON -> if (german) "Reisezweck später als 7 Tage nach der Fahrt eingetragen" else "purpose entered more than 7 days after the trip"
        Note.NO_ODOMETER -> if (german) "Kilometerstand unbekannt" else "odometer unknown"
        Note.KM_MISSING -> if (german) "Kilometer vor dieser Fahrt nicht erfasst" else "kilometres before this trip not recorded"
        Note.KM_BACKWARDS -> if (german) "Kilometerstand niedriger als nach der vorigen Fahrt" else "odometer lower than after the previous trip"
        Note.CLOCK_CHANGED -> if (german) "Uhr des Telefons wurde zurückgestellt" else "clock of the phone was set back"
        Note.DAMAGED -> if (german) "BESCHÄDIGT: stimmt nicht mit der Prüfsumme überein" else "DAMAGED: does not match the checksum"
    }
}
