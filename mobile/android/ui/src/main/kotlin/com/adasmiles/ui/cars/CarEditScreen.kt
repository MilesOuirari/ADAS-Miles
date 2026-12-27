package com.adasmiles.ui.cars

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.DatePicker
import androidx.compose.material3.DatePickerDialog
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.SelectableDates
import androidx.compose.material3.rememberDatePickerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.isElectric
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.Scene
import com.adasmiles.ui.SceneLook
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Field
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Shapes
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.SwitchRow
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.pro.Locked
import java.time.Instant
import java.time.ZoneId
import java.time.ZoneOffset

/** All entries about a car. */
@Composable
fun CarEditScreen(deps: UiDeps, id: Long, night: Boolean, go: (String) -> Unit, back: () -> Unit) {
    val model = milesModel("car$id") { CarEditViewModel(deps, it, id) }
    val ready by model.ready.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    val form = model.form
    var deleting by rememberSaveable { mutableStateOf(false) }
    var searching by rememberSaveable { mutableStateOf(id == 0L) }
    val f = format
    val title = stringResource(if (id == 0L) R.string.car_add else R.string.car_edit)
    if (!ready) { Page(title, back) {}; return }
    val leave = guarded(form::changed, back)
    if (searching) {
        Page(title, leave) {
            CarSearch({ e, german -> model.choose(e, german); searching = false })
            Gap(Space.l)
            Button(stringResource(R.string.car_by_hand), { searching = false }, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.pencil)
        }
        return
    }
    val valid = CarForm.Item.entries.map { form.item(it).collectAsStateWithLifecycle().value to it }.none { form.error(it.second) }
    val name by form.name.collectAsStateWithLifecycle()
    val plate by form.plate.collectAsStateWithLifecycle()
    val energy = Energy.valueOf(form.energy.collectAsStateWithLifecycle().value)
    val paint by form.paint.collectAsStateWithLifecycle()
    val paints = pro.has(ProFeature.PAINTS)
    Page(title, leave, bottom = { Button(stringResource(R.string.save), { model.save(back) }, Modifier.fillMaxWidth(), icon = Icons.check, enabled = valid) }) {
        deps.views.Scene(Scene.Parked, SceneLook(night = night, paint = paint), Modifier.fillMaxWidth().height(200.dp).clip(Shapes.panel))
        Gap(Space.l)
        if (paints) PaintChoice(paint, { form.set("paint", it) }) else Locked(ProFeature.PAINTS) { go(Routes.PRO) }
        Gap(Space.l)
        Field(name, { form.set("name", it) }, stringResource(R.string.car_name))
        Gap(Space.m)
        Field(plate, { form.set("plate", it) }, stringResource(R.string.car_plate), hint = stringResource(R.string.car_plate_hint))
        ListRow(stringResource(R.string.car_from_list), icon = Icons.search, onClick = { searching = true }, last = true, modifier = Modifier.padding(top = Space.s))

        Section(stringResource(R.string.car_engine))
        Gap(Space.s)
        Choice(Energy.entries, energy, { stringResource(it.label) }, { form.set("energy", it.name) })
        Entry(form, CarForm.Item.POWER, R.string.entry_power, "kW")
        if (!energy.isElectric) Entry(form, CarForm.Item.LITRES, R.string.entry_litres, "l")
        Entry(form, CarForm.Item.OFFICIAL, R.string.entry_official, f.useUnit(energy), R.string.entry_official_hint)
        Entry(form, CarForm.Item.PRICE, R.string.entry_price, "${f.currencySymbol}/${f.energyUnit(energy)}")

        Section(stringResource(R.string.car_body))
        Entry(form, CarForm.Item.MASS, R.string.entry_mass, "kg", R.string.entry_mass_hint)
        Entry(form, CarForm.Item.DRAG, R.string.entry_drag, "m²", R.string.entry_drag_hint)
        Entry(form, CarForm.Item.ODOMETER, R.string.entry_odometer, f.distanceUnit, R.string.entry_odometer_hint)

        Section(stringResource(R.string.car_camera))
        Hint(stringResource(R.string.measure_why), Modifier.padding(vertical = Space.s))
        Measurements(form)
        if (id != 0L) { Gap(Space.xxl); Button(stringResource(R.string.car_delete), { deleting = true }, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.trash) }
    }
    if (deleting) Confirm(stringResource(R.string.car_delete), stringResource(R.string.car_delete_text), stringResource(R.string.delete), { deleting = false; model.delete(back) }, { deleting = false })
}

@Composable
private fun Entry(form: CarForm, item: CarForm.Item, label: Int, unit: String, hint: Int? = null) {
    val text by form.item(item).collectAsStateWithLifecycle()
    val f = format
    Field(
        text, { form.set(item, it) }, stringResource(label), Modifier.padding(top = Space.m), suffix = unit, hint = hint?.let { stringResource(it) }, number = true,
        error = if (form.error(item)) stringResource(R.string.field_range, f.plain(item.from), f.plain(item.to)) else null,
    )
}

/** What the receipt says. Three numbers are enough. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun FillUpScreen(deps: UiDeps, carId: Long, back: () -> Unit) {
    val model = milesModel("fill$carId") { FillUpViewModel(deps, it, carId) }
    val amount by model.amount.collectAsStateWithLifecycle()
    val price by model.price.collectAsStateWithLifecycle()
    val odometer by model.odometer.collectAsStateWithLifecycle()
    val full by model.full.collectAsStateWithLifecycle()
    val day by model.day.collectAsStateWithLifecycle()
    val valid by model.valid.collectAsStateWithLifecycle()
    var picking by rememberSaveable { mutableStateOf(false) }
    val f = format
    val car = model.car.collectAsStateWithLifecycle().value ?: run { Page("", back) {}; return }
    val electric = car.energy.isElectric
    val range = @Composable { from: Double, to: Double -> stringResource(R.string.field_range, f.plain(from), f.plain(to)) }
    Page(
        stringResource(if (electric) R.string.charge_add else R.string.fill_up_add), guarded(model::changed, back),
        bottom = { Button(stringResource(R.string.save), { model.save(back) }, Modifier.fillMaxWidth(), icon = Icons.check, enabled = valid) },
    ) {
        Hint(carName(car))
        Field(
            amount, { model.set("amount", it) }, stringResource(if (electric) R.string.fill_energy else R.string.fill_amount), Modifier.padding(top = Space.m), suffix = f.energyUnit(car.energy),
            number = true, error = if (amount.isNotBlank() && model.amountOf(amount) == null) range(0.5, 300.0) else null,
        )
        Field(
            price, { model.set("price", it) }, stringResource(R.string.entry_price), Modifier.padding(top = Space.m), suffix = "${f.currencySymbol}/${f.energyUnit(car.energy)}",
            number = true, error = if (price.isNotBlank() && model.priceOf(price) == null) range(0.01, 20.0) else null,
        )
        Field(
            odometer, { model.set("odometer", it) }, stringResource(R.string.entry_odometer), Modifier.padding(top = Space.m), suffix = f.distanceUnit, hint = stringResource(R.string.fill_odometer_hint),
            number = true, error = if (model.odometerTooLow(odometer)) stringResource(R.string.fill_odometer_low) else if (odometer.isNotBlank() && model.odometerOf(odometer) == null) range(0.0, 3_000_000.0) else null,
        )
        val a = model.amountOf(amount)
        val p = model.priceOf(price)
        if (a != null && p != null) Text(stringResource(R.string.fill_total, f.money(a * p)), Modifier.padding(top = Space.l))
        Gap(Space.m)
        SwitchRow(stringResource(if (electric) R.string.charge_full else R.string.fill_full), full, { model.set("full", it) }, detail = stringResource(R.string.fill_full_hint))
        ListRow(stringResource(R.string.fill_day), detail = f.dayYear(Format.at(day)), icon = Icons.calendar, onClick = { picking = true }, last = true)
    }
    if (picking) {
        val today = deps.now()
        val state = rememberDatePickerState(Format.utc(Format.at(day).toLocalDate()), selectableDates = object : SelectableDates { override fun isSelectableDate(utcTimeMillis: Long) = utcTimeMillis <= today })
        DatePickerDialog(
            { picking = false },
            confirmButton = {
                TextButton(stringResource(R.string.ok), {
                    // Keeps the time of the day, so that several entries of one day stay in order.
                    state.selectedDateMillis?.let { d -> model.set("day", Instant.ofEpochMilli(d).atZone(ZoneOffset.UTC).toLocalDate().atTime(Format.at(day).toLocalTime()).atZone(ZoneId.systemDefault()).toInstant().toEpochMilli()) }
                    picking = false
                })
            }, dismissButton = { TextButton(stringResource(R.string.cancel), { picking = false }) },
        ) { DatePicker(state) }
    }
}
