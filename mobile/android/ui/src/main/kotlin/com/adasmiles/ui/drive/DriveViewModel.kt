package com.adasmiles.ui.drive

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.ViewMode
import com.adasmiles.ui.UiDeps
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/** What lies over the road picture. */
enum class DrivePanel { NONE, DESTINATION, HEAD_UP_HELP, SECOND_PHONE, HEAD_UP }

class DriveViewModel(private val deps: UiDeps, private val saved: SavedStateHandle) : ViewModel() {
    val panel: StateFlow<DrivePanel> = saved.getStateFlow("panel", DrivePanel.NONE)

    /** The last answer to a wish, for example that no map app is installed. */
    val refused: StateFlow<Refusal?> get() = refusedFlow
    private val refusedFlow = MutableStateFlow<Refusal?>(null)

    enum class Refusal { NOT_WHILE_DRIVING, NO_MAP_APP }

    /** Places where trips ended, the most frequent first: one touch instead of typing. */
    val destinations: StateFlow<List<String>> = deps.trips.trips.map(::frequentPlaces).stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    fun open(p: DrivePanel, standing: Boolean) {
        refusedFlow.value = null
        when (p) {
            // The phone has to be laid down for it: nothing to do at speed.
            DrivePanel.HEAD_UP_HELP, DrivePanel.SECOND_PHONE, DrivePanel.HEAD_UP -> {
                if (!deps.pro.status.value.has(ProFeature.HEAD_UP)) return
                if (!standing && deps.drive.state.value.phase != DrivePhase.DEMO) { refusedFlow.value = Refusal.NOT_WHILE_DRIVING; return }
            }
            else -> Unit
        }
        saved["panel"] = p
    }

    fun close() { saved["panel"] = DrivePanel.NONE; refusedFlow.value = null }
    fun refusalSeen() { refusedFlow.value = null }

    fun nextView() {
        viewModelScope.launch { deps.settings.update { it.copy(view = ViewMode.entries[(it.view.ordinal + 1) % ViewMode.entries.size]) } }
    }

    fun navigateTo(place: String) {
        if (place.isBlank()) return
        if (deps.navigation.navigateTo(place.trim())) {
            saved["panel"] = DrivePanel.NONE
            deps.system.enterPictureInPicture()
        } else {
            refusedFlow.value = Refusal.NO_MAP_APP
            saved["panel"] = DrivePanel.DESTINATION
        }
    }

    fun end() { saved["panel"] = DrivePanel.NONE; deps.drive.stop() }
    fun saveIncident() = deps.drive.saveIncident()
    fun recalibrate() = deps.drive.recalibrate()

    companion object {
        fun frequentPlaces(trips: List<TripRecord>): List<String> = trips.filter { !it.demo && it.endPlace.isNotBlank() }
            .groupingBy { it.endPlace.trim() }.eachCount().entries.sortedWith(compareByDescending<Map.Entry<String, Int>> { it.value }.thenBy { it.key }).take(4).map { it.key }
    }
}
