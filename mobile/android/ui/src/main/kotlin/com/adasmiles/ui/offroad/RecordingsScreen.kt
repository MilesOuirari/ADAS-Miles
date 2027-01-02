package com.adasmiles.ui.offroad

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.OffRoadRecording
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Empty
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.ShareFailed
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/** Packing a recording takes minutes, so it goes on while the phone is turned. */
class RecordingsViewModel(private val deps: UiDeps) : ViewModel() {
    /** Null until the list was read. */
    val recordings: StateFlow<List<OffRoadRecording>?> = (deps.offRoad?.recordings ?: flowOf(emptyList())).stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), null)

    /** The one that is being packed. */
    val packing: StateFlow<String?> get() = packingFlow
    private val packingFlow = MutableStateFlow<String?>(null)
    val failed: StateFlow<Boolean> get() = failedFlow
    private val failedFlow = MutableStateFlow(false)

    fun share(id: String) {
        if (packingFlow.value != null) return
        packingFlow.value = id
        viewModelScope.launch {
            try { deps.offRoad?.shareRecording(id)?.let { deps.system.share(it, "application/zip") } ?: run { failedFlow.value = true } } finally { packingFlow.value = null }
        }
    }
    fun failureSeen() { failedFlow.value = false }
    fun delete(id: String) { viewModelScope.launch { deps.offRoad?.deleteRecording(id) } }
    fun deleteAll() { viewModelScope.launch { deps.offRoad?.deleteAllRecordings() } }
}

/** What was recorded off-road. It stays until somebody deletes it, so the page says how much room it takes. */
@Composable
fun RecordingsScreen(deps: UiDeps, back: () -> Unit) {
    val model = milesModel { RecordingsViewModel(deps) }
    val recordings by model.recordings.collectAsStateWithLifecycle()
    val packing by model.packing.collectAsStateWithLifecycle()
    val failed by model.failed.collectAsStateWithLifecycle()
    var deleting by rememberSaveable { mutableStateOf<String?>(null) }
    var clearing by rememberSaveable { mutableStateOf(false) }
    val f = format
    Page(stringResource(R.string.recordings), back) {
        val list = recordings ?: return@Page
        if (list.isEmpty()) { Empty(Icons.record, stringResource(R.string.recordings_none), stringResource(R.string.recordings_none_text)); return@Page }
        Note(
            stringResource(if (packing == null) R.string.recordings_text else R.string.recordings_packing_text),
            title = if (packing == null) pluralStringResource(R.plurals.recordings_sum, list.size, list.size, f.size(list.sumOf { it.bytes }).toString()) else stringResource(R.string.recordings_packing),
        )
        Gap(Space.m)
        for (r in list.sortedByDescending { it.timeMillis }) {
            val t = Format.at(r.timeMillis)
            Row(Modifier.fillMaxWidth().heightIn(min = 72.dp).padding(vertical = Space.s), Arrangement.spacedBy(Space.xs), Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(stringResource(R.string.incident_when, f.dayYear(t), f.clock(t)))
                    Hint(stringResource(R.string.recording_about, f.position(r.seconds.toDouble()), f.size(r.bytes).toString()))
                }
                IconButton(Icons.share, stringResource(R.string.share), { model.share(r.id) }, enabled = packing == null)
                IconButton(Icons.trash, stringResource(R.string.delete), { deleting = r.id }, enabled = packing != r.id)
            }
        }
        if (list.size > 1) { Gap(Space.l); Button(stringResource(R.string.recordings_delete_all), { clearing = true }, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.trash, enabled = packing == null) }
    }
    val id = deleting
    if (id != null) Confirm(stringResource(R.string.recording_delete), stringResource(R.string.incident_delete_text), stringResource(R.string.delete), { deleting = null; model.delete(id) }, { deleting = null })
    if (clearing) Confirm(stringResource(R.string.recordings_delete_ask), stringResource(R.string.recordings_delete_text), stringResource(R.string.delete), { clearing = false; model.deleteAll() }, { clearing = false })
    if (failed) ShareFailed(model::failureSeen)
}
