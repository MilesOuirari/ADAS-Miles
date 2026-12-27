package com.adasmiles.drive.accident

import android.content.Context
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.coordinates
import com.adasmiles.drive.R
import java.io.File
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

/** Puts a report into words for the PDF, in the language of the phone. */
internal class AccidentText(private val context: Context) {
    private val german = context.resources.getBoolean(R.bool.logbook_german)
    private val locale = if (german) Locale.GERMANY else Locale.UK
    private val day = DateTimeFormatter.ofPattern(if (german) "dd.MM.yyyy" else "dd MMM yyyy", locale)
    private val time = DateTimeFormatter.ofPattern("HH:mm", locale)

    fun sheet(r: AccidentReport, photos: List<File>, nowMillis: Long): AccidentSheet {
        val start = r.start()
        val now = Instant.ofEpochMilli(nowMillis).atZone(ZoneId.systemDefault())
        // Somebody else was there in almost every case: leave room for him.
        val others = r.other.filter { it != OtherParty() }.ifEmpty { listOf(OtherParty()) }
        return AccidentSheet(
            title = text(R.string.report_title),
            parts = listOf(
                Part(text(R.string.report_where), listOf(
                    Entry(text(R.string.report_date), start.format(day)), Entry(text(R.string.report_time), start.format(time)),
                    Entry(text(R.string.report_place), r.place, wide = true),
                    Entry(text(R.string.report_position), r.coordinates.orEmpty()),
                    Entry(text(R.string.report_injured), r.injured?.let { text(if (it) R.string.report_yes else R.string.report_no) }.orEmpty()),
                )),
                Part(text(R.string.report_own), listOf(
                    Entry(text(R.string.report_driver), r.ownDriver), Entry(text(R.string.report_insurer), r.ownInsurer),
                    Entry(text(R.string.report_car), r.ownCar), Entry(text(R.string.report_plate), r.ownPlate),
                    Entry(text(R.string.report_damage), r.ownDamage, lines = 2),
                )),
            ) + others.mapIndexed { i, o -> other(if (others.size == 1) text(R.string.report_other) else text(R.string.report_other_no, i + 1), o) } + listOf(
                Part(text(R.string.report_witnesses), listOf(Entry(text(R.string.report_witness_names), r.witnesses, lines = 2))),
                Part(text(R.string.report_police), listOf(Entry(text(R.string.report_station), r.policeStation), Entry(text(R.string.report_file_number), r.policeNumber))),
                Part(text(R.string.report_story), listOf(Entry(text(R.string.report_story_label), r.whatHappened, lines = 5))),
            ),
            photosTitle = text(R.string.report_photos), photos = photos, photo = { text(R.string.report_photo, it) },
            notice = text(R.string.report_notice, "${now.format(day)}, ${now.format(time)}"),
            page = { i, n -> text(R.string.logbook_page, i, n) },
        )
    }

    private fun other(title: String, o: OtherParty) = Part(title, listOf(
        Entry(text(R.string.report_name), o.name), Entry(text(R.string.report_phone), o.phone),
        Entry(text(R.string.report_address), o.address, wide = true),
        Entry(text(R.string.report_car), o.car), Entry(text(R.string.report_plate), o.plate),
        Entry(text(R.string.report_insurer), o.insurer), Entry(text(R.string.report_policy), o.policyNumber),
    ))

    private fun text(id: Int, vararg values: Any) = context.getString(id, *values)
}
