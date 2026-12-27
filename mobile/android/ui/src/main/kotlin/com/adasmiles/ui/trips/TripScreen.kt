package com.adasmiles.ui.trips

import androidx.activity.compose.LocalActivity
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.AlertDialog
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.DriveScore
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.Tip
import com.adasmiles.contracts.TipKind
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.isElectric
import com.adasmiles.ui.Format
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Empty
import com.adasmiles.ui.design.Field
import com.adasmiles.ui.design.Figure
import com.adasmiles.ui.design.Figures
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Meter
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Shapes
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.SwitchRow
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.pro.Locked

/** One trip: where, how much, how well, and what it was for. */
@Composable
fun TripScreen(deps: UiDeps, id: Long, go: (String) -> Unit, back: (() -> Unit)?) {
    val model = milesModel("trip$id") { TripViewModel(deps, it, id) }
    val state by model.state.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    var deleting by rememberSaveable { mutableStateOf(false) }
    var sharing by rememberSaveable { mutableStateOf(false) }
    val failed by model.failed.collectAsStateWithLifecycle()
    // Whoever goes back has finished. If the app ends instead, what was typed waits in the saved state.
    val app = LocalActivity.current as? LifecycleOwner
    DisposableEffect(model) { onDispose { if (app?.lifecycle?.currentState?.isAtLeast(Lifecycle.State.STARTED) == true) model.saveChanges() } }

    val ui = when (val s = state) {
        TripViewModel.State.Loading -> { Page("", back) {}; return }
        TripViewModel.State.Gone -> { Page(stringResource(R.string.trip), back) { Empty(Icons.route, stringResource(R.string.trip_gone), stringResource(R.string.trip_gone_text)) }; return }
        is TripViewModel.State.Ready -> s.ui
    }
    val trip = ui.trip
    val f = format
    val costs = pro.has(ProFeature.TRIP_COST)
    Page(
        tripTitle(trip), back,
        actions = {
            // Whoever ends the drive after an accident lands here.
            if (!trip.demo && deps.now() - trip.endMillis in 0..ACCIDENT_MS) IconButton(Icons.help, stringResource(R.string.accident_help), { go(Routes.ACCIDENTS) })
            if (trip.file != null && !trip.demo) IconButton(Icons.share, stringResource(R.string.trip_share), { sharing = true })
            IconButton(Icons.trash, stringResource(R.string.trip_delete), { deleting = true })
        },
    ) {
        val start = Format.at(trip.startMillis, trip.zoneId)
        Hint(stringResource(R.string.trip_when_long, f.dayYear(start), f.clock(start), f.clock(trip.endMillis, trip.zoneId)))
        if (trip.demo) { Gap(Space.m); Note(stringResource(R.string.trip_demo_note)) }
        Gap(Space.l)
        Course(model, ui, costs)
        Gap(Space.l)
        Totals(ui, costs)
        if (trip.file != null && pro.has(ProFeature.REPLAY)) {
            Gap(Space.l)
            Button(stringResource(R.string.trip_replay), { go(Routes.replay(id)) }, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.replay)
        }
        Diagrams(model, ui, costs)
        if (!trip.demo) {
            if (pro.has(ProFeature.COACH)) { Section(stringResource(R.string.score)); Score(ui) }
            Purpose(model)
        }
        val missing = listOfNotNull(
            ProFeature.REPLAY.takeIf { trip.file != null }, ProFeature.TRIP_COST, ProFeature.COACH.takeIf { !trip.demo },
        ).filterNot(pro::has)
        if (missing.isNotEmpty()) { Gap(Space.xl); Locked(*missing.toTypedArray()) { go(Routes.PRO) } }
    }
    if (deleting) Confirm(
        stringResource(R.string.trip_delete_title), listOfNotNull(R.string.trip_delete_text, R.string.trip_delete_logbook.takeIf { !trip.demo }).map { stringResource(it) }.joinToString(" "), stringResource(R.string.delete),
        { deleting = false; model.delete { back?.invoke() } }, { deleting = false },
    )
    if (sharing) ShareDialog({ sharing = false; model.share(it) }, { sharing = false })
    if (failed) AlertDialog(
        model::failureSeen, confirmButton = { TextButton(stringResource(R.string.ok), model::failureSeen) }, title = { Text(stringResource(R.string.share_failed)) },
        text = { Text(stringResource(R.string.share_failed_text), style = Type.body) }, shape = Shapes.panel,
    )
}

/** How long after a drive the help for accidents is offered with it. */
private const val ACCIDENT_MS = 30 * 60_000L

/** Route and place chosen in the diagrams. */
@Composable
private fun ColumnScope.Course(model: TripViewModel, ui: TripUi, costs: Boolean) {
    val route by model.route.collectAsStateWithLifecycle()
    val points by model.points.collectAsStateWithLifecycle()
    val cursor by model.cursor.collectAsStateWithLifecycle()
    val track = route ?: return
    val f = format
    var byUse by rememberSaveable { mutableStateOf(false) }
    val seconds = cursor?.let { m -> points.firstOrNull { it.distanceM >= m }?.t }
    val top = remember(track, byUse) { track.points.maxOf { if (byUse) it.use ?: 0f else it.speed }.coerceAtLeast(0.1f) }
    val shown = byUse && costs
    // A few extreme metres after a start would leave the rest without contrast.
    val high = if (shown) minOf(top, 20f * if (ui.car.energy.isElectric) 2 else 1) else top
    RouteShape(
        track, { q -> if (shown) q.use?.let { it / high } else q.speed / high }, seconds, stringResource(R.string.route_description, f.distance(ui.trip.totals.distanceM).toString()),
        { f.distance(it).toString().replace(Regex("[.,]0(?=\\D)"), "") }, Modifier.fillMaxWidth().height(280.dp), scaleSteps = if (f.miles) Format.MILE else 1000.0,
    )
    Gap(Space.m)
    if (costs) {
        Choice(listOf(false, true), byUse, { stringResource(if (it) R.string.route_by_use else R.string.route_by_speed) }, { byUse = it })
        Gap(Space.m)
    }
    RampBar()
    Row(Modifier.fillMaxWidth().padding(top = Space.xs), Arrangement.SpaceBetween) {
        val unit = if (shown) f.useUnit(ui.car.energy) else f.speedUnit
        Text("0", style = Type.tiny, color = Miles.colors.quiet)
        Text((if (shown) f.number(high.toDouble()) else f.speedNumber(high.toDouble()).toString()) + "\u00A0" + unit, style = Type.tiny, color = Miles.colors.quiet)
    }
}

@Composable
private fun Totals(ui: TripUi, costs: Boolean) {
    val f = format
    val t = ui.trip.totals
    val per100 = t.per100Km
    Figures(
        *listOfNotNull(
            f.distance(t.distanceM) to stringResource(R.string.trip_distance),
            Measure(f.duration(t.drivingS + t.standingS), "") to if (t.standingS >= 60) stringResource(R.string.trip_standing, f.duration(t.standingS)) else stringResource(R.string.trip_time),
            if (costs) Measure(f.money(t.cost), "") to stringResource(R.string.trip_cost) else null,
            if (costs && per100 != null) f.use(per100, ui.car.energy) to stringResource(R.string.trip_use) else null,
            f.speed(t.averageSpeed) to stringResource(R.string.trip_average),
            f.speed(t.maxSpeed) to stringResource(R.string.trip_max),
        ).toTypedArray(),
    )
    if (costs) Hint(stringResource(R.string.trip_estimate, f.number(t.co2Kg, 1)), Modifier.padding(top = Space.m))
    if (t.coverage < 0.95) Hint(stringResource(R.string.trip_coverage, f.percent(t.coverage)), Modifier.padding(top = Space.s))
}

@Composable
private fun Diagrams(model: TripViewModel, ui: TripUi, costs: Boolean) {
    val points by model.points.collectAsStateWithLifecycle()
    val cursor by model.cursor.collectAsStateWithLifecycle()
    if (points.size < 3 || points.last().distanceM < 100) return
    val f = format
    val x = remember(points) { points.map { it.distanceM } }
    val unit = if (f.miles) Format.MILE else 1000.0
    val km: (Double) -> String = { m -> f.number(m / unit, if (points.last().distanceM < 4 * unit) 1 else 0) + if (m == 0.0) "\u00A0" + f.distanceUnit else "" }
    val chosen = cursor?.let { m -> points.firstOrNull { it.distanceM >= m } ?: points.last() }

    Section(stringResource(R.string.diagrams))
    if (chosen == null) Hint(stringResource(R.string.diagrams_touch)) else Here(chosen, ui, f, costs)

    val speeds = remember(points, f) {
        Profile(x, points.map { f.speedNumber(it.speed.toDouble()).toFloat() }, points.map { p -> p.limitKmh.takeIf { it > 0 }?.let { f.speedNumber(it / 3.6).toFloat() } }.takeIf { l -> l.any { it != null } })
    }
    ChartTitle(stringResource(R.string.chart_speed), f.speedUnit, if (speeds.steps != null) stringResource(R.string.chart_limit) else null)
    ProfileChart(speeds, cursor, model::moveCursor, km, stringResource(R.string.chart_speed_description, f.speed(ui.trip.totals.averageSpeed).toString(), f.speed(ui.trip.totals.maxSpeed).toString()), xUnit = unit)

    if (costs && points.any { it.energyPer100Km != null }) {
        val use = remember(points) { Profile(x, smooth(points)) }
        ChartTitle(stringResource(R.string.chart_use), f.useUnit(ui.car.energy))
        ProfileChart(use, cursor, model::moveCursor, km, stringResource(R.string.chart_use_description), xUnit = unit, height = 130.dp)
    }
    if (points.count { it.altitude != null } > points.size / 2) {
        val heights = remember(points) { Profile(x, points.map { it.altitude }) }
        ChartTitle(stringResource(R.string.chart_height), "m")
        ProfileChart(heights, cursor, model::moveCursor, km, stringResource(R.string.chart_height_description, f.number(ui.trip.totals.climbM)), fromZero = false, xUnit = unit, height = 110.dp)
    }
}

/** Mean of neighbours: the use of a single second jumps between zero and full throttle and shows nothing. */
internal fun smooth(points: List<TripPoint>, reach: Int = 3): List<Float?> = points.indices.map { i ->
    if (points[i].energyPer100Km == null) null
    else points.subList((i - reach).coerceAtLeast(0), (i + reach + 1).coerceAtMost(points.size)).mapNotNull { it.energyPer100Km }.average().toFloat()
}

@Composable
private fun ChartTitle(name: String, unit: String, dashed: String? = null) = FlowRow(Modifier.fillMaxWidth().padding(top = Space.xl, bottom = Space.s), Arrangement.SpaceBetween) {
    Row(horizontalArrangement = Arrangement.spacedBy(Space.s)) {
        Text(name, Modifier.alignByBaseline(), style = Type.strong)
        Hint(unit, Modifier.alignByBaseline())
    }
    if (dashed != null) Hint(dashed)
}

@Composable
private fun Here(p: TripPoint, ui: TripUi, f: Format, costs: Boolean) = Figures(
    *listOfNotNull(
        f.speed(p.speed.toDouble()) to stringResource(R.string.here_at, f.distance(p.distanceM.toDouble()).toString()),
        if (costs) (p.energyPer100Km?.let { f.use(it.toDouble(), ui.car.energy) } ?: Measure("–", "")) to stringResource(R.string.here_use) else null,
    ).toTypedArray(), modifier = Modifier.padding(top = Space.s),
)

@Composable
private fun Score(ui: TripUi) {
    val score = ui.score
    if (score == null) { Hint(stringResource(R.string.score_none)); return }
    Row(Modifier.fillMaxWidth().padding(top = Space.s), Arrangement.spacedBy(Space.xl), Alignment.CenterVertically) {
        Figure(Measure(score.total.toString(), stringResource(R.string.score_of)), stringResource(R.string.score_total))
    }
    Gap(Space.m)
    ScorePart(stringResource(R.string.score_distance), score.distance)
    ScorePart(stringResource(R.string.score_smooth), score.smooth)
    ScorePart(stringResource(R.string.score_limits), score.limits)
    ScorePart(stringResource(R.string.score_economy), score.economy)
    for (t in ui.tips) { Gap(Space.m); TipNote(t) }
}

@Composable
private fun ScorePart(name: String, value: Int) = Column(Modifier.fillMaxWidth().padding(vertical = Space.s), Arrangement.spacedBy(Space.s)) {
    Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween) {
        Text(name, Modifier.weight(1f), style = Type.small)
        // No number is better than one that rests on two minutes.
        Text(if (value == DriveScore.UNKNOWN) stringResource(R.string.score_unknown) else value.toString(), style = Type.small, color = if (value == DriveScore.UNKNOWN) Miles.colors.faint else Miles.colors.ink)
    }
    if (value != DriveScore.UNKNOWN) Meter(value / 100f)
}

@Composable
private fun TipNote(t: Tip) {
    val f = format
    val n = t.value.toInt()
    val text = when (t.kind) {
        TipKind.KEEP_DISTANCE -> stringResource(R.string.tip_distance, f.percent(t.value / 100))
        TipKind.BRAKE_EARLIER -> if (n > 0) pluralStringResource(R.plurals.tip_brake, n, n) else stringResource(R.string.tip_brake_early)
        TipKind.START_GENTLY -> if (n > 0) pluralStringResource(R.plurals.tip_start, n, n) else stringResource(R.string.tip_start_gently)
        TipKind.SLOW_IN_CORNERS -> pluralStringResource(R.plurals.tip_corner, n, n)
        TipKind.WATCH_LIMIT -> maxOf(1, n).let { pluralStringResource(R.plurals.tip_limit, it, it) }
        TipKind.LOWER_TOP_SPEED -> stringResource(R.string.tip_top_speed, f.speed(t.value).toString())
        TipKind.SWITCH_OFF_ENGINE -> maxOf(1, n).let { pluralStringResource(R.plurals.tip_engine, it, it) }
        TipKind.WELL_DONE -> stringResource(R.string.tip_well_done)
    }
    val saving = t.saving?.let { " " + stringResource(R.string.tip_saving, f.money(it)) } ?: ""
    Note(text + saving, icon = if (t.kind == TipKind.WELL_DONE) Icons.check else Icons.info)
}

@Composable
private fun Purpose(model: TripViewModel) {
    val d = model.draft.collectAsStateWithLifecycle().value ?: return
    val changed by model.changed.collectAsStateWithLifecycle()
    Section(stringResource(R.string.purpose))
    Hint(stringResource(R.string.purpose_about))
    Gap(Space.m)
    Choice(TripPurpose.entries.filter { it != TripPurpose.OPEN || d.purpose == TripPurpose.OPEN }, d.purpose, { stringResource(it.label) }, { p -> model.edit { it.copy(purpose = p) } })
    val b = d.business
    if (d.purpose == TripPurpose.BUSINESS) {
        Gap(Space.m)
        Field(b.destination, { v -> model.edit { it.copy(business = b.copy(destination = v)) } }, stringResource(R.string.business_destination), hint = stringResource(R.string.business_destination_hint))
        Field(b.reason, { v -> model.edit { it.copy(business = b.copy(reason = v)) } }, stringResource(R.string.business_reason))
        Field(b.partner, { v -> model.edit { it.copy(business = b.copy(partner = v)) } }, stringResource(R.string.business_partner))
        Field(b.detour, { v -> model.edit { it.copy(business = b.copy(detour = v)) } }, stringResource(R.string.business_detour))
        Hint(stringResource(R.string.business_when), Modifier.padding(top = Space.s))
    }
    if (d.purpose == TripPurpose.PRACTICE) {
        Gap(Space.m)
        Field(b.partner, { v -> model.edit { it.copy(business = b.copy(partner = v)) } }, stringResource(R.string.practice_companion))
    }
    if (d.purpose != TripPurpose.OPEN) Field(d.note, { v -> model.edit { it.copy(note = v) } }, stringResource(R.string.note), Modifier.padding(top = Space.s), lines = 2)
    if (changed) { Gap(Space.m); Button(stringResource(R.string.save), model::save, Modifier.fillMaxWidth(), icon = Icons.check) }
}

@Composable
private fun ShareDialog(onShare: (Boolean) -> Unit, onDismiss: () -> Unit) {
    var places by rememberSaveable { mutableStateOf(false) }
    AlertDialog(
        onDismiss, title = { Text(stringResource(R.string.trip_share)) }, shape = Shapes.panel,
        text = {
            Column {
                Text(stringResource(if (places) R.string.share_with_places else R.string.share_without_places), style = Type.body)
                SwitchRow(stringResource(R.string.share_places), places, { places = it }, last = true)
            }
        },
        confirmButton = { TextButton(stringResource(R.string.share), { onShare(places) }) }, dismissButton = { TextButton(stringResource(R.string.cancel), onDismiss) },
    )
}
