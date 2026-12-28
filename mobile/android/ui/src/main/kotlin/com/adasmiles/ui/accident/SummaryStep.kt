package com.adasmiles.ui.accident

import androidx.compose.foundation.layout.fillMaxWidth
import android.text.format.DateFormat
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DatePicker
import androidx.compose.material3.DatePickerDialog
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.SelectableDates
import androidx.compose.material3.TimeInput
import androidx.compose.material3.rememberDatePickerState
import androidx.compose.material3.rememberTimePickerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Shapes
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.format
import java.time.Instant
import java.time.LocalDate
import java.time.LocalTime
import java.time.ZoneOffset
import kotlin.math.abs
import kotlinx.coroutines.launch

@Composable
internal fun ExportButton(model: AccidentViewModel) {
    val exporting by model.exporting.collectAsStateWithLifecycle()
    Button(stringResource(if (exporting) R.string.logbook_working else R.string.accident_export), model::export, Modifier.fillMaxWidth(), icon = Icons.share, enabled = !exporting)
}

/** Everything at a glance: what is there, what is missing, and the way to each part. */
@Composable
internal fun Summary(deps: UiDeps, model: AccidentViewModel, report: AccidentReport, trouble: AccidentViewModel.Trouble?) {
    val settings by deps.settings.settings.collectAsStateWithLifecycle()
    var picking by rememberSaveable { mutableStateOf(false) }
    val f = format
    if (trouble == AccidentViewModel.Trouble.NoExport) { Note(stringResource(R.string.share_failed_text), title = stringResource(R.string.share_failed), kind = NoteKind.CAUTION); Gap(Space.m) }
    val time = Format.at(report.timeMillis, report.zoneId)
    ListRow(stringResource(R.string.accident_time), detail = "${f.dayYear(time)}, ${f.clock(time)}", icon = Icons.clock, onClick = { picking = true })
    for (s in AccidentStep.entries - AccidentStep.SUMMARY) {
        val missing = report.missing(s)
        val started = report.isStarted(s)
        ListRow(
            stringResource(s.title), onClick = { model.open(s) }, last = s == AccidentStep.STORY,
            detail = when {
                !started -> stringResource(R.string.accident_open)
                missing.isNotEmpty() -> stringResource(R.string.accident_missing, missing.map { stringResource(it) }.joinToString(", "))
                s == AccidentStep.PHOTOS -> pluralStringResource(R.plurals.accident_photo_count, report.photos.size, report.photos.size)
                else -> stringResource(R.string.accident_done)
            },
            icon = if (started && missing.isEmpty()) Icons.check else Icons.pencil, iconTint = if (started && missing.isEmpty()) Miles.colors.accentInk else Miles.colors.quiet,
            trailing = { Icon(Icons.next, null, tint = Miles.colors.faint) },
        )
    }

    Section(stringResource(R.string.accident_you))
    Entry(report.ownDriver, R.string.accident_driver, WORDS) { model.edit { copy(ownDriver = it) } }
    Entry(report.ownInsurer, R.string.accident_insurer, WORDS) { model.edit { copy(ownInsurer = it) } }
    Entry(report.ownPlate, R.string.accident_plate, PLATE) { model.edit { copy(ownPlate = it) } }
    Entry(report.ownCar, R.string.accident_car, WORDS) { model.edit { copy(ownCar = it) } }

    Gap(Space.xl)
    val days = settings.keepReplayDays
    Note(stringResource(R.string.accident_recording) + if (days > 0) " " + pluralStringResource(R.plurals.accident_recording_days, days, days) else "", icon = Icons.route)
    Videos(deps, report.timeMillis)
    Gap(Space.m)
    Note(stringResource(R.string.accident_tell), icon = Icons.clock)
    Gap(Space.m)
    Note(stringResource(R.string.accident_by_hand), icon = Icons.pencil)

    if (picking) TimeDialog(report, deps.now(), { millis -> model.edit { copy(timeMillis = millis) }; picking = false }) { picking = false }
}

/** Videos of incidents around the [time] of the report. They are deleted much earlier than the trip. */
@Composable
private fun Videos(deps: UiDeps, time: Long) {
    val shelf = deps.incidents ?: return
    val clips by shelf.clips.collectAsStateWithLifecycle(emptyList())
    val scope = rememberCoroutineScope()
    val near = clips.filter { abs(it.timeMillis - time) < NEAR_MS }
    if (near.isEmpty()) return
    val going = near.filter { !it.kept }
    Gap(Space.m)
    if (going.isEmpty()) Note(pluralStringResource(R.plurals.accident_videos_kept, near.size, near.size), icon = Icons.record)
    else Note(
        pluralStringResource(R.plurals.accident_videos, going.size, going.size), icon = Icons.record, action = stringResource(R.string.incident_keep_clip),
        onAction = { scope.launch { deps.disk.write { for (c in going) shelf.keep(c.id, true) } } },
    )
}

/** The report may be begun hours later, at home. */
private const val NEAR_MS = 24 * 3_600_000L

/** First the day, then the time, both as the clocks at the place of the accident show it. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun TimeDialog(report: AccidentReport, now: Long, onChoose: (Long) -> Unit, onDismiss: () -> Unit) {
    val old = Format.at(report.timeMillis, report.zoneId)
    var day by rememberSaveable { mutableStateOf<Long?>(null) }
    val cancel = @Composable { TextButton(stringResource(R.string.cancel), onDismiss) }
    val chosen = day
    if (chosen == null) {
        val state = rememberDatePickerState(Format.utc(old.toLocalDate()), selectableDates = object : SelectableDates { override fun isSelectableDate(utcTimeMillis: Long) = utcTimeMillis <= now })
        DatePickerDialog(
            onDismiss, confirmButton = { TextButton(stringResource(R.string.next), { day = state.selectedDateMillis?.let { Instant.ofEpochMilli(it).atZone(ZoneOffset.UTC).toLocalDate().toEpochDay() } }) },
            dismissButton = cancel,
        ) { DatePicker(state) }
    } else {
        val state = rememberTimePickerState(old.hour, old.minute, DateFormat.is24HourFormat(LocalContext.current))
        AlertDialog(
            onDismiss, title = { Text(stringResource(R.string.accident_time)) }, text = { TimeInput(state) }, shape = Shapes.panel, dismissButton = cancel,
            confirmButton = { TextButton(stringResource(R.string.ok), { onChoose(LocalDate.ofEpochDay(chosen).atTime(LocalTime.of(state.hour, state.minute)).atZone(old.zone).toInstant().toEpochMilli().coerceAtMost(now)) }) },
        )
    }
}
