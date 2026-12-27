package com.adasmiles.ui.cars

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.isElectric
import com.adasmiles.trip.Costs
import com.adasmiles.trip.FuelLearning
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Facts
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hairline
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.pro.Locked
import kotlin.math.abs

@Composable
fun carName(car: CarProfile): String = car.name.ifBlank { stringResource(R.string.car_unnamed) }

/** The car, its fill-ups and what they have taught. */
@Composable
fun CarScreen(deps: UiDeps, go: (String) -> Unit) {
    val model = milesModel { CarViewModel(deps) }
    val ui by model.ui.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    val car = ui.car
    val f = format
    var deleting by rememberSaveable { mutableLongStateOf(0) }
    Page(carName(car), actions = { IconButton(Icons.pencil, stringResource(R.string.car_edit), { go(Routes.carEdit(car.id)) }) }) {
        if (ui.cars.size > 1) { Choice(ui.cars.map { it.id }, car.id, { id -> ui.cars.find { it.id == id }?.let { carName(it) } ?: "" }, model::choose, scrolls = true); Gap(Space.l) }
        if (car.isUnknown) {
            Note(stringResource(R.string.hint_car), icon = Icons.car, action = stringResource(R.string.hint_car_action), onAction = { go(Routes.carEdit(car.id)) })
            Gap(Space.l)
        }
        Hint(listOf(stringResource(car.energy.label), stringResource(R.string.car_power, f.number(car.powerKw)), stringResource(R.string.car_mass, f.number(car.massKg)), car.plate).filter { it.isNotBlank() }.joinToString(", "))

        Section(stringResource(R.string.learned))
        if (pro.has(ProFeature.TRIP_COST)) LearnedText(car) else Locked(ProFeature.TRIP_COST) { go(Routes.PRO) }

        Section(stringResource(if (car.energy.isElectric) R.string.charges else R.string.fill_ups))
        if (car.id != 0L) { Gap(Space.s); Button(stringResource(if (car.energy.isElectric) R.string.charge_add else R.string.fill_up_add), { go(Routes.fillUp(car.id)) }, Modifier.fillMaxWidth(), icon = Icons.plus) ; Gap(Space.s) }
        if (ui.fillUps.isEmpty()) Hint(stringResource(R.string.fill_ups_none), Modifier.padding(top = Space.s))
        for (x in ui.fillUps) FillUpRow(car, x, ui.intervals[x.timeMillis], { deleting = x.id }, last = x === ui.fillUps.last())

        if (ui.months.isNotEmpty() && pro.has(ProFeature.TRIP_COST)) {
            Section(stringResource(R.string.car_months))
            Hint(stringResource(R.string.car_months_text))
            for (m in ui.months) MonthRow(car, m, last = m === ui.months.last())
        }

        Section(stringResource(R.string.cars_more))
        Button(stringResource(R.string.car_add), { go(Routes.carEdit(0)) }, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.plus)
    }
    if (deleting != 0L) Confirm(stringResource(R.string.fill_up_delete), stringResource(R.string.fill_up_delete_text), stringResource(R.string.delete), { model.deleteFillUp(deleting); deleting = 0 }, { deleting = 0 })
}

@Composable
private fun LearnedText(car: CarProfile) {
    val f = format
    val percent = f.percent(abs(car.learnedFactor - 1))
    val learned = learnedOf(car)
    val text = when (learned) {
        Learned.NOTHING -> stringResource(if (car.energy.isElectric) R.string.learned_nothing_electric else R.string.learned_nothing)
        Learned.SAME -> stringResource(R.string.learned_same)
        Learned.MORE -> stringResource(R.string.learned_more, percent)
        Learned.LESS -> stringResource(R.string.learned_less, percent)
    }
    Text(text, Modifier.padding(top = Space.s))
    if (learned != Learned.NOTHING) Hint(stringResource(R.string.learned_how), Modifier.padding(top = Space.s))
}

/** What the month has cost by the trips, and what was paid at the pump in it. */
@Composable
private fun MonthRow(car: CarProfile, m: Costs.Month, last: Boolean) {
    val f = format
    Row(Modifier.fillMaxWidth().heightIn(min = 56.dp).padding(vertical = Space.s), Arrangement.spacedBy(Space.m), Alignment.CenterVertically) {
        Column(Modifier.weight(1f), Arrangement.spacedBy(2.dp)) {
            Text(f.month(m.month))
            Facts(f.distanceKm(m.distanceKm).toString(), if (m.paid > 0) stringResource(if (car.energy.isElectric) R.string.car_month_charged else R.string.car_month_filled, f.money(m.paid)) else null)
        }
        Text(f.money(m.cost), style = Type.strong)
    }
    if (!last) Hairline()
}

@Composable
private fun FillUpRow(car: CarProfile, x: FillUp, interval: FuelLearning.Interval?, onDelete: () -> Unit, last: Boolean) = Column {
    val f = format
    Row(Modifier.fillMaxWidth().heightIn(min = 72.dp).padding(vertical = Space.s), Arrangement.spacedBy(Space.m), Alignment.CenterVertically) {
        Column(Modifier.weight(1f), Arrangement.spacedBy(2.dp)) {
            Text(f.dayYear(Format.at(x.timeMillis)))
            val odometer = x.odometerKm?.let { f.odometer(it).toString() }
            Facts(f.pricePerUnit(x.pricePerUnit, car.energy), odometer, if (!x.full) stringResource(R.string.fill_up_part) else null)
            // Between two full tanks the real use is known exactly.
            interval?.per100Km?.let { Hint(stringResource(R.string.fill_up_real, f.use(it, car.energy).toString())) }
        }
        Column(horizontalAlignment = Alignment.End, verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(f.energy(x.amount, car.energy).toString(), style = Type.strong)
            Hint(f.money(x.amount * x.pricePerUnit))
        }
        IconButton(Icons.trash, stringResource(R.string.fill_up_delete_label, f.dayYear(Format.at(x.timeMillis))), onDelete, tint = Miles.colors.quiet)
    }
    if (!last) Hairline()
}
