package com.adasmiles.ui.trips

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DriveScore
import com.adasmiles.contracts.Tip
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.trip.Coach
import com.adasmiles.ui.UiDeps
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

data class TripUi(
    val trip: TripRecord, val car: CarProfile, val score: DriveScore?, val tips: List<Tip>,
)

/** What the driver enters about the trip. */
data class TripDraft(val purpose: TripPurpose, val business: BusinessDetails, val note: String)

class TripViewModel(private val deps: UiDeps, private val saved: SavedStateHandle, private val id: Long) : ViewModel() {
    sealed interface State { data object Loading : State; data object Gone : State; data class Ready(val ui: TripUi) : State }

    private val record = deps.trips.trip(id).distinctUntilChanged()

    val state: StateFlow<State> = combine(record, deps.cars.cars, deps.cars.removed, deps.trips.trips) { t, cars, removed, all ->
        if (t == null) return@combine State.Gone
        // Its unit counts, also if the car was deleted since.
        val car = (cars + removed).find { it.id == t.carId } ?: deps.cars.active.value
        State.Ready(TripUi(t, car, if (t.demo) null else Coach.score(t.totals), if (t.demo) emptyList() else Coach.tips(t, car, all)))
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), State.Loading)

    val points: StateFlow<List<TripPoint>> get() = pointsFlow
    private val pointsFlow = MutableStateFlow<List<TripPoint>>(emptyList())
    /** Null while it is read, or if there are no places. */
    val route: StateFlow<RouteTrack?> get() = routeFlow
    private val routeFlow = MutableStateFlow<RouteTrack?>(null)

    /** Chosen place in the diagrams, in metres from the start. */
    val cursor: StateFlow<Float?> = saved.getStateFlow("cursor", null)
    fun moveCursor(metres: Float) { saved["cursor"] = metres }

    init {
        viewModelScope.launch {
            val points = deps.trips.points(id)
            pointsFlow.value = points
            val file = record.filterNotNull().first().file ?: return@launch
            routeFlow.value = withContext(Dispatchers.Default) { deps.views.openReplay(file)?.use { RouteTrack.of(it, points) } }
        }
    }

    // Purpose. The draft lives in the saved state until it is saved.

    init { deps.tripDrafts.remove(id)?.let(::keep) }

    val draft: StateFlow<TripDraft?> get() = draftFlow
    private val draftFlow = MutableStateFlow(saved.get<ArrayList<String>>("draft")?.let { TripDraft(TripPurpose.valueOf(it[0]), BusinessDetails(it[1], it[2], it[3], it[4]), it[5]) })

    val changed: StateFlow<Boolean> = combine(record, draftFlow) { t, d -> t != null && d != null && d != draftOf(t) }.stateIn(viewModelScope, SharingStarted.Eagerly, false)

    init {
        viewModelScope.launch { record.filterNotNull().collect { if (saved.get<ArrayList<String>>("draft") == null) draftFlow.value = draftOf(it) } }
    }

    private fun draftOf(t: TripRecord) = TripDraft(t.purpose, t.business, t.note)

    fun edit(change: (TripDraft) -> TripDraft) {
        val d = change(draftFlow.value ?: return)
        draftFlow.value = d
        keep(d)
    }

    private fun keep(d: TripDraft) {
        saved["draft"] = arrayListOf(d.purpose.name, d.business.destination, d.business.reason, d.business.partner, d.business.detour, d.note)
    }

    fun save() {
        val d = draft.value ?: return
        viewModelScope.launch {
            // The page may be closing.
            val done = withContext(NonCancellable) {
                val stored = deps.disk.write { deps.trips.edit(id, d.purpose, d.business, d.note) }
                if (stored) deps.tripDrafts.remove(id) else deps.tripDrafts[id] = d
                stored
            }
            if (done) saved["draft"] = null
        }
    }

    /** On the way out of the page. */
    fun saveChanges() { if (saved.get<ArrayList<String>>("draft") != null) save() }

    fun delete(then: () -> Unit) { viewModelScope.launch { if (deps.disk.write { deps.trips.delete(id) }) then() } }

    /** Without places unless the driver asks for them. */
    fun share(keepPlaces: Boolean) {
        viewModelScope.launch {
            val address = deps.trips.shareReplay(id, keepPlaces)
            if (address == null) failedFlow.value = true else deps.system.share(address, "application/octet-stream")
        }
    }
    val failed: StateFlow<Boolean> get() = failedFlow
    private val failedFlow = MutableStateFlow(false)
    fun failureSeen() { failedFlow.value = false }
}
