package com.adasmiles.ui.home

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Format
import com.adasmiles.ui.Grant
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.cars.isUnknown
import com.adasmiles.ui.drive.DriveViewModel
import com.adasmiles.ui.trips.TripSum
import com.adasmiles.ui.trips.energyOf
import java.time.YearMonth
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn

/** Things worth doing before the next drive, most important first. */
enum class HomeHint {
    ALLOW_CAMERA, ALLOW_LOCATION, LOCATION_OFF, ALLOW_NOTIFICATIONS, STORAGE_FULL, TOO_HOT, NO_GYROSCOPE, CAMERA_BROKEN,
    SET_UP_CAR, TRIAL_ENDS, OPEN_TRIPS,
}

/** At most [max] hints: more than that nobody reads. */
fun homeHints(problems: Set<Problem>, car: CarProfile, pro: ProStatus, openTrips: Int, usesLogbook: Boolean, max: Int = 3): List<HomeHint> = buildList {
    if (Problem.NO_CAMERA_PERMISSION in problems) add(HomeHint.ALLOW_CAMERA)
    if (Problem.NO_LOCATION_PERMISSION in problems) add(HomeHint.ALLOW_LOCATION) else if (Problem.LOCATION_OFF in problems) add(HomeHint.LOCATION_OFF)
    if (Problem.CAMERA_FAILED in problems || Problem.MODEL_FAILED in problems) add(HomeHint.CAMERA_BROKEN)
    if (Problem.STORAGE_FULL in problems) add(HomeHint.STORAGE_FULL)
    if (Problem.TOO_HOT in problems) add(HomeHint.TOO_HOT)
    if (Problem.NOTIFICATIONS_OFF in problems) add(HomeHint.ALLOW_NOTIFICATIONS)
    if (Problem.NO_GYROSCOPE in problems) add(HomeHint.NO_GYROSCOPE)
    if (car.isUnknown) add(HomeHint.SET_UP_CAR)
    if (pro.kind == ProKind.TRIAL && pro.daysLeft in 1..2) add(HomeHint.TRIAL_ENDS)
    // Only for people who keep a logbook: the others would be told the same after every trip.
    if (usesLogbook && openTrips > 0) add(HomeHint.OPEN_TRIPS)
}.take(max)

data class HomeUi(val lastTrip: TripRecord? = null, val month: YearMonth, val sum: TripSum = TripSum(0, 0.0, 0.0, 0.0, 0.0), val energy: Energy? = null, val hints: List<HomeHint> = emptyList(), val openTrips: Int = 0, val trialDays: Int = 0)

class HomeViewModel(private val deps: UiDeps, private val saved: SavedStateHandle) : ViewModel() {
    private fun month() = YearMonth.from(Format.at(deps.now()))

    val ui: StateFlow<HomeUi> = combine(
        deps.trips.trips, deps.cars.active, combine(deps.cars.cars, deps.cars.removed) { own, old -> own + old }, deps.pro.status, deps.drive.state.map { it.problems },
    ) { trips, car, cars, pro, problems ->
        val real = trips.filter { !it.demo }
        val now = month()
        val thisMonth = real.filter { YearMonth.from(Format.at(it.startMillis, it.zoneId)) == now }
        val open = real.count { it.purpose == TripPurpose.OPEN }
        HomeUi(
            real.maxByOrNull { it.startMillis }, now, TripSum.of(thisMonth), energyOf(thisMonth, cars),
            homeHints(problems, car, pro, open, usesLogbook = real.any { it.purpose == TripPurpose.BUSINESS }), open, pro.daysLeft,
        )
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), HomeUi(month = month()))

    val places: StateFlow<List<String>> = deps.trips.trips.map(DriveViewModel::frequentPlaces).stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    /** The page for a destination is open. */
    val choosing: StateFlow<Boolean> = saved.getStateFlow("choosing", false)
    fun choose(on: Boolean) { saved["choosing"] = on }

    /** False if a permission has to be answered first: without camera and location there is nothing to show. */
    fun start(): Boolean {
        val g = deps.system.grants.value
        if (g[AppPermission.CAMERA] != Grant.GRANTED && g[AppPermission.LOCATION] != Grant.GRANTED) { allow(AppPermission.CAMERA); return false }
        deps.drive.start()
        return true
    }

    fun demo() = deps.drive.startDemo()

    fun allow(p: AppPermission) {
        if (deps.system.grants.value[p] == Grant.BLOCKED) deps.system.open(if (p == AppPermission.NOTIFICATIONS) SystemPage.NOTIFICATIONS else SystemPage.APP)
        else deps.system.request(p)
    }

    fun openLocation() = deps.system.open(SystemPage.LOCATION)
}
