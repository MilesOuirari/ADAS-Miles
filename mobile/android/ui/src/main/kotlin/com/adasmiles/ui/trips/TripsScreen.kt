package com.adasmiles.ui.trips

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.cars.carName
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Empty
import com.adasmiles.ui.design.Facts
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.PageBar
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.sideInsets
import com.adasmiles.ui.design.sky
import com.adasmiles.ui.design.softEdges
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.stateIn

data class TripsUi(val loaded: Boolean = false, val any: Boolean = false, val months: List<TripMonth> = emptyList(), val cars: List<CarProfile> = emptyList(), val filter: TripFilter = TripFilter(), val practice: Boolean = false)

class TripsViewModel(deps: UiDeps, private val saved: SavedStateHandle) : ViewModel() {
    val ui: StateFlow<TripsUi> = combine(
        deps.trips.trips, deps.cars.cars, saved.getStateFlow("purpose", ""), saved.getStateFlow("car", 0L),
    ) { trips, cars, purpose, car ->
        val filter = TripFilter(TripPurpose.entries.find { it.name == purpose }, car.takeIf { id -> cars.any { it.id == id } })
        TripsUi(true, trips.isNotEmpty(), monthsOf(trips, filter), cars, filter, trips.any { it.purpose == TripPurpose.PRACTICE })
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), TripsUi())

    fun show(purpose: TripPurpose?) { saved["purpose"] = purpose?.name ?: "" }
    fun showCar(id: Long?) { saved["car"] = id ?: 0L }
}

/** All trips by month. With room for it the chosen trip stands beside the list. */
@Composable
fun TripsScreen(deps: UiDeps, go: (String) -> Unit) {
    val model = milesModel { TripsViewModel(deps, it) }
    val ui by model.ui.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    var beside by rememberSaveable { mutableLongStateOf(0) }
    BoxWithConstraints(Modifier.fillMaxSize().sky()) {
        val two = maxWidth >= 840.dp
        val list = @Composable { m: Modifier ->
            TripList(ui, model, pro.has(ProFeature.TRIP_COST), if (two) beside.takeIf { it != 0L } ?: ui.months.firstOrNull()?.trips?.firstOrNull()?.id ?: 0 else 0, { if (two) beside = it else go(Routes.trip(it)) }, go, m)
        }
        if (two) Row {
            list(Modifier.weight(0.45f).fillMaxHeight())
            val id = beside.takeIf { b -> ui.months.any { m -> m.trips.any { it.id == b } } } ?: ui.months.firstOrNull()?.trips?.firstOrNull()?.id
            Box(Modifier.weight(0.55f).fillMaxHeight()) { if (id != null) TripScreen(deps, id, go, null) }
        } else list(Modifier.fillMaxSize())
    }
}

@Composable
private fun TripList(ui: TripsUi, model: TripsViewModel, costs: Boolean, chosen: Long, onTrip: (Long) -> Unit, go: (String) -> Unit, modifier: Modifier) = Column(modifier, horizontalAlignment = Alignment.CenterHorizontally) {
    PageBar(stringResource(R.string.trips), null) {
        IconButton(Icons.book, stringResource(R.string.logbook), { go(Routes.LOGBOOK) })
        IconButton(Icons.learner, stringResource(R.string.practice), { go(Routes.PRACTICE) })
    }
    if (ui.loaded && !ui.any) {
        Empty(Icons.route, stringResource(R.string.trips_none), stringResource(R.string.trips_none_text), Modifier.padding(horizontal = Space.page))
        return@Column
    }
    val f = format
    val byId = ui.cars.associateBy { it.id }
    val scroll = rememberLazyListState()
    LazyColumn(Modifier.fillMaxSize().softEdges(scroll).windowInsetsPadding(sideInsets()), scroll, horizontalAlignment = Alignment.CenterHorizontally) {
        item {
            Column(Modifier.widthIn(max = Space.column).fillMaxWidth().padding(horizontal = Space.page)) {
                val all = stringResource(R.string.trips_all)
                Choice(listOf(null) + TripPurpose.entries, ui.filter.purpose, { it?.let { p -> stringResource(p.label) } ?: all }, model::show, scrolls = true)
                if (ui.cars.size > 1) {
                    Gap(Space.s)
                    val allCars = stringResource(R.string.trips_all_cars)
                    Choice(listOf<Long?>(null) + ui.cars.map { it.id }, ui.filter.carId, { id -> byId[id]?.let { carName(it) } ?: allCars }, model::showCar, scrolls = true)
                }
                if (ui.loaded && ui.months.isEmpty()) Hint(stringResource(R.string.trips_filter_none), Modifier.padding(vertical = Space.xl))
            }
        }
        for (m in ui.months) {
            item(key = m.month.toString()) {
                Column(Modifier.widthIn(max = Space.column).fillMaxWidth().padding(horizontal = Space.page).padding(top = Space.xl, bottom = Space.s)) {
                    Text(f.month(m.month), Modifier.semantics { heading() }, style = Type.heading)
                    if (m.sum.trips > 0) {
                        val count = pluralStringResource(R.plurals.trips_count, m.sum.trips, m.sum.trips)
                        // Cars with different units have no common consumption.
                        val energy = m.trips.mapNotNull { byId[it.carId]?.energy }.distinct().singleOrNull() ?: Energy.PETROL.takeIf { ui.cars.size == 1 }
                        val use = m.sum.per100Km?.takeIf { costs && energy != null }?.let { f.use(it, energy!!).toString() }
                        Facts(count, f.distance(m.sum.metres).toString(), if (costs) f.money(m.sum.cost) else null, use)
                    }
                }
            }
            items(m.trips, key = { it.id }) { t ->
                TripRow(t, costs, { onTrip(t.id) }, Modifier.widthIn(max = Space.column).padding(horizontal = Space.page), chosen = t.id == chosen, last = t === m.trips.last())
            }
        }
        item { Spacer(Modifier.padding(bottom = Space.xl)) }
    }
}
