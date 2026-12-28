package com.adasmiles.ui.welcome

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.trip.CarCatalogue
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Format
import com.adasmiles.ui.Grant
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.cars.CarForm
import java.util.Locale
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.launch

/** Raised when the meaning of the safety notice changes; everybody has to accept it again. */
const val TERMS_VERSION = 1

enum class Step { SEES, LIMITS, PRIVATE, SAFETY, CAMERA, LOCATION, NOTIFICATIONS, CAR, MEASURE, READY }

internal val Step.permission
    get() = when (this) {
        Step.CAMERA -> AppPermission.CAMERA
        Step.LOCATION -> AppPermission.LOCATION
        Step.NOTIFICATIONS -> AppPermission.NOTIFICATIONS
        else -> null
    }

/** Steps of the first start. Those that are done already are left out, for example permissions that are granted. */
fun stepsFor(newcomer: Boolean, accepted: Boolean, grants: Map<AppPermission, Grant>): List<Step> = Step.entries.filter {
    when (it) {
        Step.SAFETY -> !accepted || newcomer
        Step.CAMERA -> newcomer && grants[AppPermission.CAMERA] != Grant.GRANTED
        Step.LOCATION -> newcomer && grants[AppPermission.LOCATION] != Grant.GRANTED
        Step.NOTIFICATIONS -> newcomer && grants[AppPermission.NOTIFICATIONS] != Grant.GRANTED
        else -> newcomer
    }
}

class WelcomeViewModel(private val deps: UiDeps, private val saved: SavedStateHandle) : ViewModel() {
    /** Fixed at the beginning: a permission that is granted on the way must not shift the steps. */
    val steps: List<Step> = saved.get<ArrayList<String>>("steps")?.map(Step::valueOf)
        ?: deps.settings.settings.value.let { stepsFor(!it.onboardingDone, it.acceptedTermsVersion >= TERMS_VERSION, deps.system.grants.value) }
            .also { saved["steps"] = ArrayList(it.map(Step::name)) }

    val index: StateFlow<Int> = saved.getStateFlow("index", 0)
    val ticked: StateFlow<Boolean> = saved.getStateFlow("ticked", false)
    val car = CarForm(saved).apply {
        if (!filled) fill(deps.cars.active.value, Format(Locale.getDefault(), deps.settings.settings.value.miles))
    }

    fun tick(on: Boolean) { saved["ticked"] = on }

    fun next() {
        val now = steps[index.value]
        if (now == Step.SAFETY) {
            if (!ticked.value) return
            viewModelScope.launch { deps.settings.update { it.copy(acceptedTermsVersion = TERMS_VERSION) } }
        }
        if (now == Step.MEASURE) saveCar()
        // READY has buttons of its own. If only the notice was new, accepting it was all.
        if (index.value < steps.lastIndex) saved["index"] = index.value + 1
    }

    /** False on the first page: then the system may leave the app. */
    fun back(): Boolean {
        // A permission that was allowed meanwhile has nothing to ask any more and would only lead forward again.
        saved["index"] = (index.value - 1 downTo 0).firstOrNull { i -> steps[i].permission.let { it == null || deps.system.grants.value[it] != Grant.GRANTED } } ?: return false
        return true
    }

    fun choose(entry: CarCatalogue.Entry, german: Boolean) {
        car.choose(entry, german, Format(Locale.getDefault(), deps.settings.settings.value.miles))
        next()
    }

    /** The estimate works without knowing the car, only less exactly. */
    fun skipCar() { saved["index"] = steps.indexOf(Step.READY) }

    fun finish(demo: Boolean) {
        viewModelScope.launch {
            deps.settings.update { it.copy(onboardingDone = true) }
            if (demo) deps.drive.startDemo()
        }
    }

    private fun saveCar() {
        val profile = car.profile() ?: return
        viewModelScope.launch {
            deps.disk.write {
                val id = deps.cars.save(profile)
                saved["f_id"] = id
                deps.cars.choose(id)
            }
        }
    }
}
