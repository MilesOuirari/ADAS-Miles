package com.adasmiles.ui.accident

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.coordinates
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Field
import com.adasmiles.ui.design.Figure
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Lane
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Point
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.largeText
import com.adasmiles.ui.milesModel

internal val AccidentStep.title: Int
    get() = when (this) {
        AccidentStep.SAFE -> R.string.accident_safe
        AccidentStep.INJURED -> R.string.accident_injured
        AccidentStep.POLICE -> R.string.accident_police
        AccidentStep.PHOTOS -> R.string.accident_photos
        AccidentStep.OTHERS -> R.string.accident_others
        AccidentStep.WITNESSES -> R.string.accident_witnesses
        AccidentStep.STORY -> R.string.accident_story
        AccidentStep.SUMMARY -> R.string.accident_summary
    }

/** One accident, one thing at a time. Whoever is upset reads little, so every step has one question and one way on. */
@Composable
fun AccidentScreen(deps: UiDeps, id: Long, first: AccidentStep, back: () -> Unit) {
    val model = milesModel("accident$id") { AccidentViewModel(deps, it, id, first) }
    val state by model.state.collectAsStateWithLifecycle()
    val step by model.step.collectAsStateWithLifecycle()
    val trouble by model.trouble.collectAsStateWithLifecycle()
    val unsaved by model.unsaved.collectAsStateWithLifecycle()
    // Registered for every step: the camera may have ended the process, and its answer arrives before the report is read.
    val takePhoto = rememberTakePhoto(model)
    val leave = { if (!model.back()) back() }
    BackHandler { leave() }
    if (state == AccidentViewModel.State.Gone) LaunchedEffect(Unit) { back() }
    val report = (state as? AccidentViewModel.State.Ready)?.report ?: run { Page("", leave) {}; return }

    // Every step begins at its top.
    key(step) {
        Page(
            stringResource(step.title), leave,
            actions = { if (step != AccidentStep.SUMMARY && !model.fromReport) IconButton(Icons.file, stringResource(R.string.accident_to_report), { model.open(AccidentStep.SUMMARY) }) },
            bottom = { if (step == AccidentStep.SUMMARY) ExportButton(model) else WayOn(model, report, step) },
        ) {
            if (step != AccidentStep.SUMMARY && !model.fromReport) { Lane(step.ordinal, AccidentStep.entries.size); Gap(Space.l) }
            if (unsaved) { Note(stringResource(R.string.accident_unsaved), kind = NoteKind.CAUTION, icon = Icons.storage); Gap(Space.m) }
            when (step) {
                AccidentStep.SAFE -> Safe()
                AccidentStep.INJURED -> Injured(model, report, trouble)
                AccidentStep.POLICE -> Police(model, trouble)
                AccidentStep.PHOTOS -> Photos(deps, model, report, trouble, takePhoto)
                AccidentStep.OTHERS -> Others(model, report, trouble)
                AccidentStep.WITNESSES -> Witnesses(model, report)
                AccidentStep.STORY -> Story(model, report)
                AccidentStep.SUMMARY -> Summary(deps, model, report, trouble)
            }
        }
    }
}

/** One large button that leads on. Nothing here is a duty, so leaving a step empty is as easy as filling it in. */
@Composable
private fun WayOn(model: AccidentViewModel, report: AccidentReport, step: AccidentStep) {
    val skip = stringResource(if (model.fromReport) R.string.accident_to_report else R.string.accident_skip)
    if (step == AccidentStep.SAFE) {
        val done = @Composable { m: Modifier -> Button(stringResource(R.string.accident_safe_done), { model.next(confirmed = true) }, m) }
        val later = @Composable { TextButton(skip, { model.next(confirmed = false) }) }
        if (largeText()) Column(horizontalAlignment = Alignment.CenterHorizontally) { done(Modifier.fillMaxWidth()); later() }
        else Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(Space.s), Alignment.CenterVertically) { later(); done(Modifier.weight(1f)) }
        return
    }
    // The advice about the police needs no answer: whoever goes on has read it.
    val filled = step == AccidentStep.POLICE || report.isStarted(step)
    Button(
        if (filled && !model.fromReport) stringResource(R.string.next) else skip, { model.next(confirmed = filled) },
        Modifier.fillMaxWidth(), if (filled || model.fromReport) ButtonKind.MAIN else ButtonKind.PLAIN,
    )
}

@Composable
private fun Why(text: Int) { Text(stringResource(text)); Gap(Space.m) }

@Composable
private fun Safe() {
    Why(R.string.accident_safe_why)
    Point(Icons.hazard, R.string.accident_safe_lights)
    Point(Icons.vest, R.string.accident_safe_vest)
    Point(Icons.road, R.string.accident_safe_motorway)
    Point(Icons.triangle, R.string.accident_safe_triangle)
    Gap(Space.m)
    val distances = @Composable { m: Modifier ->
        Figure(Measure("50", "m"), stringResource(R.string.accident_safe_town), m)
        Figure(Measure("100", "m"), stringResource(R.string.accident_safe_country), m)
        Figure(Measure("150", "m"), stringResource(R.string.accident_safe_far), m)
    }
    if (largeText()) Column(verticalArrangement = Arrangement.spacedBy(Space.m)) { distances(Modifier) }
    else Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(Space.m)) { distances(Modifier.weight(1f)) }
    Hint(stringResource(R.string.accident_safe_posts), Modifier.padding(top = Space.m))
}

@Composable
private fun Injured(model: AccidentViewModel, report: AccidentReport, trouble: AccidentViewModel.Trouble?) {
    val locating by model.locating.collectAsStateWithLifecycle()
    Why(R.string.accident_injured_why)
    CallButton(EMERGENCY, ButtonKind.DANGER) { model.call(EMERGENCY) }
    if (trouble is AccidentViewModel.Trouble.NoCall) NoPhone(trouble.number)

    Section(stringResource(R.string.accident_say))
    Field(report.place, { model.edit { copy(place = it) } }, stringResource(R.string.accident_place), hint = stringResource(R.string.accident_place_hint), options = SENTENCES)
    val coordinates = report.coordinates
    if (coordinates != null) Row(Modifier.fillMaxWidth().padding(top = Space.s), verticalAlignment = Alignment.CenterVertically) {
        Text(coordinates, Modifier.weight(1f), style = Type.heading)
        IconButton(Icons.close, stringResource(R.string.accident_forget_position), model::forgetPosition, tint = Miles.colors.quiet)
    } else if (locating) Hint(stringResource(R.string.accident_locating), Modifier.padding(vertical = Space.m))
    else { Gap(Space.s); Button(stringResource(R.string.accident_locate), model::locate, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.pin) }
    Gap(Space.s)
    Point(Icons.road, R.string.accident_signs)
    Point(Icons.call, R.string.accident_post_phone)

    Section(stringResource(R.string.accident_injured_ask))
    Gap(Space.s)
    Choice(listOf(true, false), report.injured, { stringResource(if (it == true) R.string.accident_yes else R.string.accident_no) }, { model.edit { copy(injured = it) } })
}

@Composable
private fun Police(model: AccidentViewModel, trouble: AccidentViewModel.Trouble?) {
    Why(R.string.accident_police_why)
    CallButton(POLICE_NUMBER, ButtonKind.PLAIN) { model.call(POLICE_NUMBER) }
    if (trouble is AccidentViewModel.Trouble.NoCall) NoPhone(trouble.number)
    Section(stringResource(R.string.accident_police_when))
    Point(Icons.heart, R.string.accident_police_injured)
    Point(Icons.search, R.string.accident_police_left)
    Point(Icons.glass, R.string.accident_police_alcohol)
    Point(Icons.people, R.string.accident_police_dispute)
    Point(Icons.warning, R.string.accident_police_damage)
    Point(Icons.key, R.string.accident_police_car)
    Point(Icons.deer, R.string.accident_police_animal)
}

private val SENTENCES = KeyboardOptions(capitalization = KeyboardCapitalization.Sentences)
internal val WORDS = KeyboardOptions(capitalization = KeyboardCapitalization.Words)
internal val PLATE = KeyboardOptions(capitalization = KeyboardCapitalization.Characters, autoCorrectEnabled = false)
private val PHONE = KeyboardOptions(keyboardType = KeyboardType.Phone)

/** One field of a report. What is typed goes to [onChange] at once and is not kept here. */
@Composable
internal fun Entry(value: String, label: Int, options: KeyboardOptions = SENTENCES, lines: Int = 1, hint: Int? = null, onChange: (String) -> Unit) =
    Field(value, onChange, stringResource(label), Modifier.padding(top = Space.s), hint = hint?.let { stringResource(it) }, lines = lines, options = options)

@Composable
private fun Others(model: AccidentViewModel, report: AccidentReport, trouble: AccidentViewModel.Trouble?) {
    var removing by rememberSaveable { mutableIntStateOf(-1) }
    Why(R.string.accident_others_why)
    val people = report.people
    people.forEachIndexed { i, o ->
        if (people.size > 1) Section(stringResource(R.string.accident_person, i + 1), trailing = {
            IconButton(Icons.trash, stringResource(R.string.accident_person_remove, i + 1), { if (o == OtherParty()) model.removePerson(i) else removing = i }, tint = Miles.colors.quiet)
        })
        Entry(o.plate, R.string.accident_plate, PLATE) { model.editPerson(i) { copy(plate = it) } }
        Entry(o.name, R.string.accident_name, WORDS) { model.editPerson(i) { copy(name = it) } }
        Entry(o.address, R.string.accident_address, WORDS) { model.editPerson(i) { copy(address = it) } }
        Entry(o.phone, R.string.accident_phone, PHONE) { model.editPerson(i) { copy(phone = it) } }
        Entry(o.insurer, R.string.accident_insurer, WORDS) { model.editPerson(i) { copy(insurer = it) } }
        Entry(o.policyNumber, R.string.accident_policy, PLATE) { model.editPerson(i) { copy(policyNumber = it) } }
        Entry(o.car, R.string.accident_car, WORDS) { model.editPerson(i) { copy(car = it) } }
    }
    Gap(Space.l)
    Button(stringResource(R.string.accident_person_add), model::addPerson, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.plus)
    if (people.any { it.insurer.isBlank() }) {
        Gap(Space.l)
        Note(
            stringResource(R.string.accident_insurer_unknown_text), title = stringResource(R.string.accident_insurer_unknown), icon = Icons.call,
            action = stringResource(R.string.accident_call, INSURER_NUMBER), onAction = { model.call(INSURER_NUMBER) },
        )
    }
    if (trouble is AccidentViewModel.Trouble.NoCall) NoPhone(trouble.number)
    if (removing >= 0) Confirm(
        stringResource(R.string.accident_person_remove_ask, removing + 1), stringResource(R.string.accident_person_remove_text), stringResource(R.string.delete),
        { model.removePerson(removing); removing = -1 }, { removing = -1 },
    )
}

@Composable
private fun Witnesses(model: AccidentViewModel, report: AccidentReport) {
    Why(R.string.accident_witnesses_why)
    Entry(report.witnesses, R.string.accident_witnesses_who, WORDS, lines = 3) { model.edit { copy(witnesses = it) } }
    Section(stringResource(R.string.accident_police_here))
    Entry(report.policeStation, R.string.accident_station, WORDS) { model.edit { copy(policeStation = it) } }
    Entry(report.policeNumber, R.string.accident_file_number, PLATE, hint = R.string.accident_file_number_hint) { model.edit { copy(policeNumber = it) } }
}

@Composable
private fun Story(model: AccidentViewModel, report: AccidentReport) {
    Note(stringResource(R.string.accident_guilt_text), title = stringResource(R.string.accident_guilt), kind = NoteKind.CAUTION)
    Gap(Space.l)
    Why(R.string.accident_story_why)
    Entry(report.whatHappened, R.string.accident_story_field, lines = 6, hint = R.string.accident_story_hint) { model.edit { copy(whatHappened = it) } }
    Entry(report.ownDamage, R.string.accident_damage, lines = 2) { model.edit { copy(ownDamage = it) } }
}
