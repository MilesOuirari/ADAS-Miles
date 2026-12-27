package com.adasmiles.ui.accident

import android.content.ActivityNotFoundException
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.AccidentStep.INJURED
import com.adasmiles.contracts.AccidentStep.OTHERS
import com.adasmiles.contracts.AccidentStep.PHOTOS
import com.adasmiles.contracts.AccidentStep.POLICE
import com.adasmiles.contracts.AccidentStep.SAFE
import com.adasmiles.contracts.AccidentStep.STORY
import com.adasmiles.contracts.AccidentStep.SUMMARY
import com.adasmiles.contracts.AccidentStep.WITNESSES
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.coordinates
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.R
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.UiDeps
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/** The other people of a report; an empty form if nobody was entered yet. */
val AccidentReport.people: List<OtherParty> get() = other.ifEmpty { listOf(OtherParty()) }

/** True if there is something from the driver in a step. Advice counts when it was confirmed. */
fun AccidentReport.isStarted(step: AccidentStep): Boolean = when (step) {
    SAFE, POLICE, SUMMARY -> step in done
    INJURED -> injured != null || place.isNotBlank()
    PHOTOS -> photos.isNotEmpty()
    OTHERS -> other.any { it != OtherParty() }
    WITNESSES -> witnesses.isNotBlank() || policeStation.isNotBlank() || policeNumber.isNotBlank()
    STORY -> whatHappened.isNotBlank() || ownDamage.isNotBlank()
}

/** Names of what the insurer will ask for and what is not there yet. Photos, witnesses and police are not always needed. */
fun AccidentReport.missing(step: AccidentStep): List<Int> = buildList {
    when (step) {
        INJURED -> {
            if (place.isBlank() && coordinates == null) add(R.string.accident_place)
            if (injured == null) add(R.string.accident_missing_injured)
        }
        OTHERS -> {
            if (people.any { it.plate.isBlank() }) add(R.string.accident_plate)
            if (people.any { it.name.isBlank() }) add(R.string.accident_name)
            if (people.any { it.insurer.isBlank() }) add(R.string.accident_insurer)
        }
        STORY -> if (whatHappened.isBlank()) add(R.string.accident_story_field)
        else -> Unit
    }
}

/**
 * Leads through the steps of one report. Everything typed goes to the repository at once, so nothing is lost when a
 * call comes in, the camera opens or the process ends. Only the way through the steps lives here.
 */
class AccidentViewModel(private val deps: UiDeps, private val saved: SavedStateHandle, val id: Long, first: AccidentStep) : ViewModel() {
    sealed interface State {
        data object Loading : State
        /** Deleted. */
        data object Gone : State
        data class Ready(val report: AccidentReport) : State
    }

    val state: StateFlow<State> = deps.accidents.report(id).map { if (it == null) State.Gone else State.Ready(it) }.stateIn(viewModelScope, SharingStarted.Eagerly, State.Loading)
    val locating: StateFlow<Boolean> = deps.accidents.locating.map { id in it }.stateIn(viewModelScope, SharingStarted.Eagerly, false)
    val unsaved: StateFlow<Boolean> get() = deps.accidents.unsaved

    fun edit(change: AccidentReport.() -> AccidentReport) = deps.accidents.update(id) { it.change() }
    fun editPerson(index: Int, change: OtherParty.() -> OtherParty) = edit { copy(other = people.mapIndexed { i, o -> if (i == index) o.change() else o }) }
    fun addPerson() = edit { copy(other = people + OtherParty()) }
    fun removePerson(index: Int) = edit { copy(other = other.filterIndexed { i, _ -> i != index }) }

    // The way through the steps

    val step: StateFlow<AccidentStep> = saved.getStateFlow("step", first)
    /** Steps to go back to. The report itself is the root: from there every step is one touch away. */
    private val way: StateFlow<ArrayList<AccidentStep>> = saved.getStateFlow("way", ArrayList())
    /** The step was opened from the report and leads back there, not to the next one. */
    val fromReport: Boolean get() = way.value.lastOrNull() == SUMMARY

    fun open(to: AccidentStep) = go(to, if (to == SUMMARY) emptyList() else way.value + step.value)

    private fun go(to: AccidentStep, back: List<AccidentStep>) {
        troubleFlow.value = null
        saved["way"] = ArrayList(back)
        saved["step"] = to
    }

    /** [confirmed]: the driver has done what the step says, and does not just skip it. */
    fun next(confirmed: Boolean) {
        val now = step.value
        if (confirmed) edit { copy(done = done + now) }
        open(if (fromReport) SUMMARY else AccidentStep.entries[now.ordinal + 1])
    }

    /** False if there is no step before this one: then the page closes. */
    fun back(): Boolean {
        val before = way.value.lastOrNull() ?: return false
        go(before, way.value.dropLast(1))
        return true
    }

    /** What did not work and has to be said on the page. */
    sealed interface Trouble {
        data class NoCall(val number: String) : Trouble
        data object NoCamera : Trouble
        data object NoPhoto : Trouble
        data object NoExport : Trouble
    }
    val trouble: StateFlow<Trouble?> get() = troubleFlow
    private val troubleFlow = MutableStateFlow<Trouble?>(null)

    fun call(number: String) { troubleFlow.value = if (deps.system.dial(number)) null else Trouble.NoCall(number) }

    // Place

    private fun granted(p: AppPermission) = deps.system.grants.value[p] == Grant.GRANTED
    private fun allow(p: AppPermission) = if (deps.system.grants.value[p] == Grant.BLOCKED) deps.system.open(SystemPage.APP) else deps.system.request(p)

    init {
        // Whoever allows it here wants to know where he is.
        viewModelScope.launch { deps.system.grants.map { it[AppPermission.LOCATION] == Grant.GRANTED }.distinctUntilChanged().drop(1).collect { if (it) deps.accidents.locate(id) } }
    }

    fun locate() { if (granted(AppPermission.LOCATION)) deps.accidents.locate(id) else allow(AppPermission.LOCATION) }
    fun forgetPosition() = edit { copy(lat = null, lon = null) }

    // Photos

    /** [open] starts the camera app with the address for the photo. */
    fun takePhoto(open: (String) -> Unit) {
        // An app that uses the camera itself may open the camera app only with the same permission.
        if (!granted(AppPermission.CAMERA)) { allow(AppPermission.CAMERA); return }
        viewModelScope.launch {
            val address = deps.accidents.newPhoto(id) ?: return@launch
            troubleFlow.value = try { open(address); null } catch (_: ActivityNotFoundException) { Trouble.NoCamera } catch (_: SecurityException) { Trouble.NoCamera }
        }
    }

    /** The camera app is closed. It may have [taken] a photo, or the driver came back without one. */
    fun photoTaken(taken: Boolean) {
        viewModelScope.launch { if (!deps.accidents.addPhoto(id, taken) && taken) troubleFlow.value = Trouble.NoPhoto }
    }

    fun deletePhoto(name: String) { viewModelScope.launch { deps.accidents.deletePhoto(id, name) } }
    fun photoPath(name: String) = deps.accidents.photoPath(id, name)

    // Document

    val exporting: StateFlow<Boolean> get() = exportingFlow
    private val exportingFlow = MutableStateFlow(false)

    fun export() {
        if (exportingFlow.value) return
        exportingFlow.value = true
        viewModelScope.launch {
            val address = deps.accidents.export(id)
            exportingFlow.value = false
            troubleFlow.value = if (address == null) Trouble.NoExport else null
            if (address == null) return@launch
            edit { copy(done = done + SUMMARY) }
            deps.system.share(address, "application/pdf")
        }
    }
}
