package com.adasmiles.ui.trips

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.DatePickerDialog
import androidx.compose.material3.DateRangePicker
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.rememberDateRangePickerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.ExportFormat
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.ui.Format
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.cars.carName
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Figures
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.pro.Locked
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId
import java.time.ZoneOffset
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

enum class Period(val label: Int) { THIS_MONTH(R.string.period_this_month), LAST_MONTH(R.string.period_last_month), THIS_YEAR(R.string.period_this_year), LAST_YEAR(R.string.period_last_year), OWN(R.string.period_own) }

/** First and last day, both included. */
data class Days(val from: LocalDate, val to: LocalDate) {
    fun fromMillis(zone: ZoneId) = from.atStartOfDay(zone).toInstant().toEpochMilli()
    /** Last millisecond of the last day, also when a day has 23 or 25 hours. */
    fun toMillis(zone: ZoneId) = to.plusDays(1).atStartOfDay(zone).toInstant().toEpochMilli() - 1
}

fun daysOf(p: Period, today: LocalDate, own: Days? = null): Days = when (p) {
    Period.THIS_MONTH -> Days(today.withDayOfMonth(1), today)
    Period.LAST_MONTH -> today.withDayOfMonth(1).minusMonths(1).let { Days(it, it.plusMonths(1).minusDays(1)) }
    Period.THIS_YEAR -> Days(today.withDayOfYear(1), today)
    Period.LAST_YEAR -> today.withDayOfYear(1).minusYears(1).let { Days(it, it.plusYears(1).minusDays(1)) }
    Period.OWN -> own ?: Days(today.withDayOfMonth(1), today)
}

/** What will be in the export, and what is still missing in it. */
data class LogbookPreview(val trips: Int, val businessM: Double, val commuteM: Double, val privateM: Double, val open: Int, val incomplete: Int) {
    companion object {
        fun of(trips: List<TripRecord>) = LogbookPreview(
            trips.size, trips.filter { it.purpose == TripPurpose.BUSINESS }.sumOf { it.totals.distanceM }, trips.filter { it.purpose == TripPurpose.COMMUTE }.sumOf { it.totals.distanceM },
            trips.filter { it.purpose != TripPurpose.BUSINESS && it.purpose != TripPurpose.COMMUTE }.sumOf { it.totals.distanceM },
            trips.count { it.purpose == TripPurpose.OPEN }, trips.count { it.purpose == TripPurpose.BUSINESS && (it.business.reason.isBlank() || it.business.destination.ifBlank { it.endPlace }.isBlank()) },
        )
    }
}

/** A car with lines in the logbook. What was driven with a [deleted] one may still have to be shown. */
data class LogbookCar(val car: CarProfile, val deleted: Boolean)

class LogbookViewModel(private val deps: UiDeps, private val saved: SavedStateHandle) : ViewModel() {
    val period: StateFlow<String> = saved.getStateFlow("period", Period.THIS_MONTH.name)
    val format: StateFlow<String> = saved.getStateFlow("format", ExportFormat.PDF.name)
    val cars: StateFlow<List<LogbookCar>> = combine(deps.cars.cars, deps.trips.logbook) { own, lines ->
        // Deleted ones with the name and plate they had last.
        val old = lines.sortedByDescending { it.trip.startMillis }.map { it.car }.distinctBy { it.id }.filter { c -> own.none { it.id == c.id } }
        own.map { LogbookCar(it, deleted = false) } + old.map { LogbookCar(it, deleted = true) }
    }.stateIn(viewModelScope, SharingStarted.Eagerly, emptyList())
    val car: StateFlow<Long> = combine(saved.getStateFlow("car", deps.cars.active.value.id), cars) { id, all ->
        id.takeIf { all.any { it.car.id == id } } ?: all.firstOrNull()?.car?.id ?: id
    }.stateIn(viewModelScope, SharingStarted.Eagerly, deps.cars.active.value.id)
    private val own: StateFlow<LongArray?> = saved.getStateFlow("own", null)
    private val zone = ZoneId.systemDefault()

    enum class Result { WORKING, FAILED }
    val result: StateFlow<Result?> get() = resultFlow
    private val resultFlow = MutableStateFlow<Result?>(null)

    private fun days(period: String, own: LongArray?) =
        daysOf(Period.valueOf(period), Instant.ofEpochMilli(deps.now()).atZone(zone).toLocalDate(), own?.let { Days(LocalDate.ofEpochDay(it[0]), LocalDate.ofEpochDay(it[1])) })

    val days: StateFlow<Days> = combine(period, own, ::days).stateIn(viewModelScope, SharingStarted.Eagerly, days(period.value, own.value))
    val preview: StateFlow<LogbookPreview> = combine(deps.trips.logbook, days, car) { lines, d, c ->
        LogbookPreview.of(lines.map { it.trip }.filter { it.carId == c && it.startMillis in d.fromMillis(zone)..d.toMillis(zone) })
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), LogbookPreview.of(emptyList()))

    fun choose(p: Period) { saved["period"] = p.name }
    fun choose(f: ExportFormat) { saved["format"] = f.name }
    fun chooseCar(id: Long) { saved["car"] = id }
    fun chooseDays(d: Days) { saved["own"] = longArrayOf(d.from.toEpochDay(), d.to.toEpochDay()); saved["period"] = Period.OWN.name }

    fun export() {
        if (resultFlow.value == Result.WORKING) return
        resultFlow.value = Result.WORKING
        viewModelScope.launch {
            val f = ExportFormat.valueOf(format.value)
            val d = days.value
            val address = deps.trips.exportLogbook(car.value, d.fromMillis(zone), d.toMillis(zone), f)
            resultFlow.value = if (address == null) Result.FAILED else null
            if (address != null) deps.system.share(address, if (f == ExportFormat.PDF) "application/pdf" else "text/csv")
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun LogbookScreen(deps: UiDeps, go: (String) -> Unit, back: () -> Unit) {
    val model = milesModel { LogbookViewModel(deps, it) }
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    val cars by model.cars.collectAsStateWithLifecycle()
    val period by model.period.collectAsStateWithLifecycle()
    val kind by model.format.collectAsStateWithLifecycle()
    val car by model.car.collectAsStateWithLifecycle()
    val days by model.days.collectAsStateWithLifecycle()
    val preview by model.preview.collectAsStateWithLifecycle()
    val result by model.result.collectAsStateWithLifecycle()
    var picking by rememberSaveable { mutableStateOf(false) }
    val f = format
    val allowed = pro.has(ProFeature.LOGBOOK_EXPORT)
    Page(
        stringResource(R.string.logbook), back,
        bottom = if (allowed) ({
            Button(stringResource(if (result == LogbookViewModel.Result.WORKING) R.string.logbook_working else R.string.logbook_export), model::export, Modifier.fillMaxWidth(), icon = Icons.share, enabled = preview.trips > 0 && result != LogbookViewModel.Result.WORKING)
        }) else null,
    ) {
        Text(stringResource(R.string.logbook_about))
        if (!allowed) { Gap(Space.l); Locked(ProFeature.LOGBOOK_EXPORT) { go(Routes.PRO) } }
        if (result == LogbookViewModel.Result.FAILED) { Gap(Space.l); Note(stringResource(R.string.share_failed_text), title = stringResource(R.string.share_failed), kind = NoteKind.CAUTION) }

        if (cars.size > 1) {
            Section(stringResource(R.string.tab_car))
            val names = cars.associate { (c, deleted) -> c.id to carName(c).let { if (deleted) stringResource(R.string.logbook_car_deleted, it) else it } }
            Choice(cars.map { it.car.id }, car, { names[it] ?: "" }, model::chooseCar)
        }
        Section(stringResource(R.string.period))
        Choice(Period.entries, Period.valueOf(period), { stringResource(it.label) }, { if (it == Period.OWN) picking = true else model.choose(it) })
        Hint(stringResource(R.string.period_days, f.date(days.from), f.date(days.to)), Modifier.padding(top = Space.m))

        Section(stringResource(R.string.logbook_content))
        if (preview.trips == 0) Hint(stringResource(R.string.logbook_empty)) else {
            Figures(
                Measure(f.number(preview.trips.toDouble()), "") to pluralStringResource(R.plurals.logbook_trips, preview.trips),
                f.distance(preview.businessM) to stringResource(R.string.purpose_business),
                f.distance(preview.commuteM) to stringResource(R.string.purpose_commute),
                f.distance(preview.privateM) to stringResource(R.string.logbook_private),
                modifier = Modifier.padding(top = Space.s),
            )
            if (preview.open + preview.incomplete > 0) {
                Gap(Space.l)
                val parts = listOfNotNull(
                    preview.open.takeIf { it > 0 }?.let { pluralStringResource(R.plurals.logbook_open, it, it) },
                    preview.incomplete.takeIf { it > 0 }?.let { pluralStringResource(R.plurals.logbook_incomplete, it, it) },
                )
                Note(parts.joinToString(" "), kind = NoteKind.CAUTION, action = stringResource(R.string.logbook_complete), onAction = { go(Routes.TRIPS) })
            }
        }
        Section(stringResource(R.string.logbook_format))
        Choice(ExportFormat.entries, ExportFormat.valueOf(kind), { stringResource(if (it == ExportFormat.PDF) R.string.logbook_pdf else R.string.logbook_csv) }, model::choose)
        Hint(stringResource(R.string.logbook_notice), Modifier.padding(top = Space.xl))
    }
    if (picking) {
        val range = rememberDateRangePickerState(Format.utc(days.from), Format.utc(days.to))
        DatePickerDialog(
            { picking = false }, confirmButton = {
                TextButton(stringResource(R.string.ok), {
                    val a = range.selectedStartDateMillis
                    val b = range.selectedEndDateMillis ?: a
                    if (a != null && b != null) model.chooseDays(Days(Instant.ofEpochMilli(a).atZone(ZoneOffset.UTC).toLocalDate(), Instant.ofEpochMilli(b).atZone(ZoneOffset.UTC).toLocalDate()))
                    picking = false
                })
            }, dismissButton = { TextButton(stringResource(R.string.cancel), { picking = false }) },
        ) { DateRangePicker(range, showModeToggle = true, title = null) }
    }
}
