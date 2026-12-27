package com.adasmiles.trip

import com.adasmiles.contracts.*
import java.time.DateTimeException
import java.time.Instant
import java.time.OffsetDateTime
import java.time.ZoneId
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.time.temporal.ChronoUnit
import java.util.Locale

/** What the logbook knows about a trip in one version of its entry. */
data class LogbookFacts(
    val carId: Long, val carName: String, val plate: String,
    /** Local time where the trip took place. */
    val start: OffsetDateTime, val end: OffsetDateTime,
    val odometerStartKm: Double?, val odometerEndKm: Double?, val distanceKm: Double,
    val purpose: TripPurpose,
    val startPlace: String, val endPlace: String,
    val business: BusinessDetails, val note: String,
) {
    /** What the driver entered, or else the place found from the position. */
    val destination get() = business.destination.ifBlank { endPlace }
}

/** The entry in readable form; null if its content is damaged. */
val LogbookEntry.facts: LogbookFacts? get() = LogbookContent.read(content)

/**
 * Canonical text of an entry: one `name=value` per line, always the same names in the same order, so the same trip
 * always gives the same hash. Backslashes and line breaks inside values are written as `\\` and `\n`.
 * Private trips and practice drives keep kilometres only: the tax office needs nothing else, and it is nobody's business.
 */
internal object LogbookContent {
    private const val HEAD = "miles-logbook=1"
    private val time = DateTimeFormatter.ISO_OFFSET_DATE_TIME

    fun write(trip: TripRecord, car: CarProfile): String {
        val zone = try { ZoneId.of(trip.zoneId) } catch (_: DateTimeException) { ZoneOffset.UTC }
        fun moment(millis: Long) = time.format(Instant.ofEpochMilli(millis).atZone(zone).toOffsetDateTime().truncatedTo(ChronoUnit.SECONDS))
        val open = trip.purpose != TripPurpose.PRIVATE && trip.purpose != TripPurpose.PRACTICE
        val business = trip.purpose == TripPurpose.BUSINESS
        return buildString {
            append(HEAD)
            fun line(name: String, value: String) { append('\n').append(name).append('=').append(escape(value)) }
            line("car", car.id.toString())
            line("carName", car.name)
            line("plate", car.plate)
            line("start", moment(trip.startMillis))
            line("end", moment(trip.endMillis))
            line("odometerStart", km(trip.odometerStartKm))
            line("odometerEnd", km(trip.odometerEndKm))
            line("distance", km(trip.totals.distanceM / 1000))
            line("purpose", trip.purpose.name)
            line("from", if (open) trip.startPlace else "")
            line("to", if (open) trip.endPlace else "")
            line("destination", if (business) trip.business.destination else "")
            line("reason", if (business) trip.business.reason else "")
            line("partner", if (business) trip.business.partner else "")
            line("detour", if (business) trip.business.detour else "")
            line("note", if (open) trip.note else "")
        }
    }

    /** Null if the text was not written by [write]. */
    fun read(content: String): LogbookFacts? = try {
        val lines = content.split('\n')
        require(lines.first() == HEAD)
        val values = lines.drop(1).associate { it.substringBefore('=') to unescape(it.substringAfter('=', "")) }
        fun text(name: String) = values[name].orEmpty()
        fun number(name: String) = text(name).toDoubleOrNull()?.takeIf { it.isFinite() }
        LogbookFacts(
            carId = text("car").toLong(), carName = text("carName"), plate = text("plate"),
            start = OffsetDateTime.parse(text("start"), time), end = OffsetDateTime.parse(text("end"), time),
            odometerStartKm = number("odometerStart"), odometerEndKm = number("odometerEnd"), distanceKm = number("distance") ?: 0.0,
            purpose = TripPurpose.valueOf(text("purpose")),
            startPlace = text("from"), endPlace = text("to"),
            business = BusinessDetails(text("destination"), text("reason"), text("partner"), text("detour")), note = text("note"),
        )
    } catch (_: IllegalArgumentException) { null } catch (_: DateTimeException) { null }

    private fun km(value: Double?) = if (value == null || !value.isFinite()) "" else "%.1f".format(Locale.ROOT, value)

    private fun escape(s: String) = s.replace("\\", "\\\\").replace("\r\n", "\\n").replace("\n", "\\n").replace("\r", "\\n")

    private fun unescape(s: String): String {
        if ('\\' !in s) return s
        val out = StringBuilder()
        var i = 0
        while (i < s.length) {
            if (s[i] == '\\' && i + 1 < s.length) { out.append(if (s[i + 1] == 'n') '\n' else s[i + 1]); i += 2 } else out.append(s[i++])
        }
        return out.toString()
    }
}
