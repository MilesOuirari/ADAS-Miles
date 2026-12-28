package com.adasmiles.ui.cars

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.FillUp
import com.adasmiles.trip.CarCatalogue
import com.adasmiles.trip.Costs
import com.adasmiles.trip.FuelLearning
import com.adasmiles.ui.Format
import com.adasmiles.ui.UiDeps
import java.time.ZoneId
import java.util.Locale
import kotlin.math.abs
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.flatMapLatest
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.mapNotNull
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

data class CarUi(
    val car: CarProfile, val cars: List<CarProfile> = emptyList(), val fillUps: List<FillUp> = emptyList(),
    /** Fill-up that ends an interval, by its time. */
    val intervals: Map<Long, FuelLearning.Interval> = emptyMap(),
    val months: List<Costs.Month> = emptyList(),
)

/** The car in use and its fill-ups. */
class CarViewModel(private val deps: UiDeps) : ViewModel() {
    @OptIn(ExperimentalCoroutinesApi::class)
    val ui: StateFlow<CarUi> = deps.cars.active.flatMapLatest { car ->
        combine(deps.cars.cars, deps.cars.fillUps(car.id), deps.trips.trips) { cars, fills, trips ->
            CarUi(
                car, cars, fills.sortedByDescending { it.timeMillis }, FuelLearning.intervals(car, fills, trips).associateBy { it.toMillis },
                Costs.perMonth(car, trips, fills, ZoneId.systemDefault()).take(12),
            )
        }
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), CarUi(deps.cars.active.value))

    fun choose(id: Long) { viewModelScope.launch { deps.disk.write { deps.cars.choose(id) } } }
    fun deleteFillUp(id: Long) { viewModelScope.launch { deps.disk.write { deps.cars.deleteFillUp(id) } } }
}

/** Nobody has said what it is: a drive makes such a car by itself. It may have been refuelled and renamed since. */
val CarProfile.isUnknown: Boolean
    get() = this == CarProfile(id = id, name = name, learnedFactor = learnedFactor, pricePerUnit = pricePerUnit, odometerKm = odometerKm, paint = paint)

/** How the learned factor is put into words. */
enum class Learned { NOTHING, SAME, MORE, LESS }

fun learnedOf(car: CarProfile): Learned = when {
    // Any usable pair of full fill-ups moves the value at least a little.
    car.learnedFactor == 1.0 -> Learned.NOTHING
    abs(car.learnedFactor - 1) < 0.015 -> Learned.SAME
    car.learnedFactor > 1 -> Learned.MORE
    else -> Learned.LESS
}

/** Entries about one car; id 0 is a new one. */
class CarEditViewModel(private val deps: UiDeps, private val saved: SavedStateHandle, private val id: Long) : ViewModel() {
    val form = CarForm(saved)
    private val format get() = Format(Locale.getDefault(), deps.settings.settings.value.miles)
    val ready: StateFlow<Boolean> get() = readyFlow
    private val readyFlow = MutableStateFlow(form.filled)

    init {
        if (!form.filled) viewModelScope.launch {
            // The car that is in use before one was set up has no id: its entries are the start for the first real one.
            val car = if (id == 0L) deps.cars.active.value.takeIf { it.id == 0L } ?: CarProfile() else deps.cars.cars.first().find { it.id == id } ?: CarProfile()
            form.fill(car, format)
            readyFlow.value = true
        }
    }

    fun choose(entry: CarCatalogue.Entry, german: Boolean) = form.choose(entry, german, format)

    fun save(then: () -> Unit) {
        val car = form.profile() ?: return
        viewModelScope.launch {
            val done = deps.disk.write {
                val stored = deps.cars.save(car)
                // Should the next step fail, a second try means this car and no further one.
                saved["f_id"] = stored
                if (id == 0L) deps.cars.choose(stored)
            }
            if (done) then()
        }
    }

    fun delete(then: () -> Unit) { viewModelScope.launch { if (deps.disk.write { deps.cars.delete(id) }) then() } }
}

/** One fill-up as typed. */
class FillUpViewModel(private val deps: UiDeps, private val saved: SavedStateHandle, private val carId: Long) : ViewModel() {
    private val format = Format(Locale.getDefault(), deps.settings.settings.value.miles)
    private val carFlow = MutableStateFlow<CarProfile?>(null)
    /** Null until the database has answered; the active car is a made-up one until then. */
    val car: StateFlow<CarProfile?> = carFlow
    val amount: StateFlow<String> = saved.getStateFlow("amount", "")
    val price: StateFlow<String> = saved.getStateFlow("price", "")
    private var usual = ""
    val odometer: StateFlow<String> = saved.getStateFlow("odometer", "")
    val full: StateFlow<Boolean> = saved.getStateFlow("full", true)
    private val time: Long = saved.get<Long>("time") ?: deps.now().also { saved["time"] = it }
    val day: StateFlow<Long> = saved.getStateFlow("day", time)
    val changed: Boolean get() = amount.value.isNotEmpty() || odometer.value.isNotEmpty() || price.value != usual || !full.value || day.value != time

    private val last: StateFlow<FillUp?> = deps.cars.fillUps(carId).map { l -> l.filter { it.odometerKm != null }.maxByOrNull { it.timeMillis } }
        .stateIn(viewModelScope, SharingStarted.Eagerly, null)

    init {
        viewModelScope.launch {
            val own = deps.cars.cars.mapNotNull { l -> l.find { it.id == carId } }.first()
            usual = format.plain(own.pricePerUnit, 3)
            if (price.value.isEmpty()) saved["price"] = usual
            carFlow.value = own
        }
    }

    fun set(name: String, value: Any) { saved[name] = value }

    /** Amounts that fit into a tank or a battery. */
    fun amountOf(text: String): Double? = format.parse(text)?.takeIf { it in 0.5..300.0 }
    fun priceOf(text: String): Double? = format.parse(text)?.takeIf { it in 0.01..20.0 }
    fun odometerOf(text: String): Double? = format.parseWhole(text)?.let { if (format.miles) it * Format.MILE / 1000 else it }?.takeIf { it in 0.0..3_000_000.0 }
    /** Lower than at a fill-up before this one: a typing error that would spoil the learned value. */
    fun odometerTooLow(text: String): Boolean { val l = last.value; val x = odometerOf(text); return l != null && x != null && day.value >= l.timeMillis && x < (l.odometerKm ?: 0.0) }

    val valid: StateFlow<Boolean> = combine(amount, price, odometer, last) { a, p, o, _ ->
        amountOf(a) != null && priceOf(p) != null && (o.isBlank() || (odometerOf(o) != null && !odometerTooLow(o)))
    }.stateIn(viewModelScope, SharingStarted.Eagerly, false)

    fun save(then: () -> Unit) {
        val a = amountOf(amount.value) ?: return
        val p = priceOf(price.value) ?: return
        viewModelScope.launch {
            val new = FillUp(carId = carId, timeMillis = day.value, amount = a, pricePerUnit = p, full = full.value, odometerKm = odometerOf(odometer.value))
            if (deps.disk.write { deps.cars.addFillUp(new) }) then()
        }
    }
}

