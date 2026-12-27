package com.adasmiles.ui.accident

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

internal const val EMERGENCY = "112"
internal const val POLICE_NUMBER = "110"
/** Finds the insurer of a German number plate. Free, day and night (dieversicherer.de). */
internal const val INSURER_NUMBER = "0800 250 260 0"

/** The report that is being written: begun not long ago and not shared yet. */
fun unfinished(reports: List<AccidentReport>, now: Long): AccidentReport? =
    reports.filter { AccidentStep.SUMMARY !in it.done && now - it.timeMillis in 0..12 * 3_600_000L }.maxByOrNull { it.timeMillis }

class AccidentsViewModel(private val deps: UiDeps) : ViewModel() {
    val reports: StateFlow<List<AccidentReport>?> = deps.accidents.reports.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), null)
    private var beginning = false

    fun begin(open: (Long) -> Unit) {
        // A second touch before the page has opened must not make a second report.
        if (beginning) return
        beginning = true
        viewModelScope.launch { open(deps.accidents.begin()); beginning = false }
    }

    fun delete(id: Long) { viewModelScope.launch { deps.accidents.delete(id) } }
}

/** Where the help begins, and all reports so far. */
@Composable
fun AccidentsScreen(deps: UiDeps, go: (String) -> Unit, back: () -> Unit) {
    val model = milesModel { AccidentsViewModel(deps) }
    val reports by model.reports.collectAsStateWithLifecycle()
    var deleting by rememberSaveable { mutableLongStateOf(0) }
    var noPhone by rememberSaveable { mutableStateOf(false) }
    val f = format
    Page(stringResource(R.string.accident_help), back) {
        Text(stringResource(R.string.accident_about))
        Gap(Space.l)
        val list = reports ?: return@Page
        val open = unfinished(list, deps.now())
        val begin = { model.begin { go(Routes.accident(it, AccidentStep.SAFE)) } }
        if (open == null) Button(stringResource(R.string.accident_start), begin, Modifier.fillMaxWidth(), icon = Icons.help, minHeight = 84.dp)
        else {
            Button(stringResource(R.string.accident_continue, f.clock(open.timeMillis, open.zoneId)), { go(Routes.accident(open.id, AccidentStep.SUMMARY)) }, Modifier.fillMaxWidth(), icon = Icons.help, minHeight = 84.dp)
            Gap(Space.m)
            Button(stringResource(R.string.accident_new), begin, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.plus)
        }
        Gap(Space.m)
        CallButton(EMERGENCY, ButtonKind.DANGER) { noPhone = !deps.system.dial(EMERGENCY) }
        if (noPhone) NoPhone(EMERGENCY)
        Hint(stringResource(R.string.accident_country), Modifier.padding(top = Space.m))

        if (list.isNotEmpty()) Section(stringResource(R.string.accident_reports))
        for (r in list) {
            val t = Format.at(r.timeMillis, r.zoneId)
            ListRow(
                r.place.ifBlank { stringResource(R.string.accident_no_place) }, detail = "${f.dayYear(t)}, ${f.clock(t)}", icon = Icons.file,
                onClick = { go(Routes.accident(r.id, AccidentStep.SUMMARY)) }, last = r === list.last(),
                trailing = { IconButton(Icons.trash, stringResource(R.string.accident_delete), { deleting = r.id }) },
            )
        }
        Hint(stringResource(R.string.accident_private), Modifier.padding(top = Space.l))
    }
    if (deleting != 0L) Confirm(
        stringResource(R.string.accident_delete_ask), stringResource(R.string.accident_delete_text), stringResource(R.string.delete),
        { model.delete(deleting); deleting = 0 }, { deleting = 0 },
    )
}

/** Opens the phone app with the number. It never calls by itself, and the driver is told so. */
@Composable
internal fun CallButton(number: String, kind: ButtonKind, onCall: () -> Unit) {
    Button(stringResource(R.string.accident_call, number), onCall, Modifier.fillMaxWidth(), kind, Icons.call, minHeight = 72.dp)
    Hint(stringResource(R.string.accident_call_how), Modifier.padding(top = Space.s))
}

@Composable
internal fun NoPhone(number: String) { Gap(Space.m); Note(stringResource(R.string.accident_no_phone, number), kind = NoteKind.CAUTION) }
