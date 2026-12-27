package com.adasmiles.ui.trips

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.Reading
import com.adasmiles.ui.Replay
import com.adasmiles.ui.ReplayMoment
import com.adasmiles.ui.UiDeps
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.mapLatest
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Plays a recording. The clock is driven by the screen, one step per picture. */
class ReplayViewModel(private val deps: UiDeps, private val saved: SavedStateHandle, id: Long) : ViewModel() {
    sealed interface State { data object Loading : State; data object Missing : State; class Ready(val replay: Replay) : State }

    val state: StateFlow<State> get() = stateFlow
    private val stateFlow = MutableStateFlow<State>(State.Loading)

    /** Seconds; also read by the 3D view from its own thread. */
    @Volatile var seconds = saved["seconds"] ?: 0.0
        private set
    val position: StateFlow<Double> get() = positionFlow
    private val positionFlow = MutableStateFlow(seconds)
    val playing: StateFlow<Boolean> get() = playingFlow
    private val playingFlow = MutableStateFlow(true)
    val rate: StateFlow<Int> = saved.getStateFlow("rate", 1)

    @OptIn(ExperimentalCoroutinesApi::class)
    val reading: StateFlow<Reading?> = combine(stateFlow, positionFlow) { s, p -> (s as? State.Ready)?.replay to (p * 10).toLong() / 10.0 }
        .distinctUntilChanged().mapLatest { (replay, at) -> withContext(Dispatchers.Default) { replay?.reading(at) } }
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(1000), null)

    init {
        viewModelScope.launch {
            val file = deps.trips.trip(id).filterNotNull().first().file
            val replay = file?.let { withContext(Dispatchers.IO) { deps.views.openReplay(it) } }
            stateFlow.value = if (replay == null || replay.length <= 0) State.Missing else State.Ready(replay)
        }
    }

    private val length get() = (stateFlow.value as? State.Ready)?.replay?.length ?: 0.0

    /** [dt] seconds of real time have passed. */
    fun tick(dt: Double) {
        if (!playingFlow.value || length <= 0) return
        val next = seconds + dt.coerceIn(0.0, 0.25) * rate.value
        if (next >= length) playingFlow.value = false
        put(next)
    }

    fun seek(to: Double) = put(to)
    fun playOrPause() {
        if (!playingFlow.value && seconds >= length - 0.1) put(0.0)
        playingFlow.value = !playingFlow.value
    }
    fun setRate(r: Int) { saved["rate"] = r }

    /** To a few seconds before the next alert, so that one sees how it came about. */
    fun nextMoment() { momentAfter((state.value as? State.Ready)?.replay?.moments.orEmpty(), seconds)?.let { put(it.seconds - LEAD_IN) } }

    private fun put(x: Double) {
        seconds = x.coerceIn(0.0, length)
        positionFlow.value = seconds
        saved["seconds"] = seconds
    }

    override fun onCleared() { (stateFlow.value as? State.Ready)?.replay?.close() }

    companion object {
        const val LEAD_IN = 3.0
        val RATES = listOf(1, 2, 4, 8)
        private val SHOWN = setOf(AlertKind.CLOSING_IN, AlertKind.TOO_CLOSE, AlertKind.PERSON_AHEAD, AlertKind.SPEEDING, AlertKind.LANE_DRIFT)

        /** Alerts that are worth a mark; hints such as "traffic ahead is moving" are not. */
        fun marks(all: List<ReplayMoment>) = all.filter { it.kind in SHOWN }.sortedBy { it.seconds }
        fun momentAfter(all: List<ReplayMoment>, seconds: Double) = marks(all).firstOrNull { it.seconds - LEAD_IN > seconds + 0.5 }
    }
}
