package com.adasmiles.ui.cars

import androidx.lifecycle.SavedStateHandle
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.isElectric
import com.adasmiles.trip.CarCatalogue
import com.adasmiles.ui.Format
import java.util.Locale
import kotlin.math.abs
import kotlinx.coroutines.flow.StateFlow

/** Reading numbers does not depend on the language, see [Format.parse]. */
private val numbers = Format(Locale.ROOT)

/**
 * Entries about a car as typed. Kept in the saved state, so nothing is lost when the phone rotates or the
 * system ends the app in the background.
 */
class CarForm(private val saved: SavedStateHandle) {
    enum class Item(val from: Double, val to: Double, /** Centimetres instead of metres. */ val cm: Boolean = false, val optional: Boolean = false, val whole: Boolean = false) {
        MASS(500.0, 7500.0, whole = true), DRAG(0.3, 6.0), POWER(10.0, 1200.0), LITRES(0.4, 9.0),
        OFFICIAL(1.0, 60.0, optional = true), PRICE(0.01, 20.0),
        WIDTH(1.2, 2.6, cm = true), BUMPER(0.3, 4.0, cm = true), OFFSET(0.0, 1.0, cm = true), ODOMETER(0.0, 3_000_000.0, optional = true, whole = true),
    }

    private fun text(name: String, start: String = ""): StateFlow<String> = saved.getStateFlow("f_$name", start)
    val name = text("name")
    val plate = text("plate")
    val energy: StateFlow<String> = text("energy", Energy.PETROL.name)
    val paint: StateFlow<Int> = saved.getStateFlow("f_paint", 0)
    /** The phone hangs left or right of the middle. */
    val offsetRight: StateFlow<Boolean> = saved.getStateFlow("f_right", false)
    private val items = Item.entries.associateWith { text(it.name) }
    fun item(i: Item): StateFlow<String> = items.getValue(i)

    fun set(field: String, value: Any) { saved["f_$field"] = value }
    fun set(i: Item, value: String) { saved["f_${i.name}"] = value }
    val filled get() = saved.get<Boolean>("f_filled") == true

    fun fill(car: CarProfile, format: Format) {
        val first = !filled
        saved["f_filled"] = true
        saved["f_id"] = car.id
        saved["f_factor"] = car.learnedFactor
        set("name", car.name); set("plate", car.plate); set("energy", car.energy.name); set("paint", car.paint)
        set("right", car.lensOffsetM > 0)
        fun put(i: Item, x: Double?, digits: Int = 2) = set(i, x?.let { format.plain(it, digits) } ?: "")
        put(Item.MASS, car.massKg, 0); put(Item.DRAG, car.dragAreaM2); put(Item.POWER, car.powerKw, 0); put(Item.LITRES, car.displacementL, 1)
        put(Item.OFFICIAL, car.officialPer100Km, 1); put(Item.PRICE, car.pricePerUnit, 3)
        put(Item.WIDTH, car.widthM * 100, 0); put(Item.BUMPER, car.lensToBumperM * 100, 0); put(Item.OFFSET, abs(car.lensOffsetM) * 100, 0)
        put(Item.ODOMETER, car.odometerKm?.let { if (format.miles) it * 1000 / Format.MILE else it }, 0)
        saved["f_miles"] = format.miles
        if (first) saved["f_start"] = entries()
    }

    private fun entries() = ArrayList((listOf(name, plate, energy, paint, offsetRight) + items.values).map { it.value.toString() })
    /** Something is not as it was in the beginning. */
    val changed: Boolean get() = saved.get<ArrayList<String>>("f_start") != entries()

    /** Takes over the technical facts; what belongs to this very car (plate, holder, colour) stays. */
    fun choose(entry: CarCatalogue.Entry, german: Boolean, format: Format) {
        val before = profile() ?: CarProfile(id = saved["f_id"] ?: 0)
        fill(
            entry.profile(german).copy(
                id = before.id, plate = before.plate, odometerKm = before.odometerKm, paint = before.paint,
                lensToBumperM = before.lensToBumperM, lensOffsetM = before.lensOffsetM,
                pricePerUnit = if (before.id != 0L && before.energy == entry.energy) before.pricePerUnit else entry.profile(german).pricePerUnit,
            ), format,
        )
    }

    fun error(i: Item): Boolean = when {
        i == Item.LITRES && isElectric -> false
        item(i).value.isBlank() -> !i.optional
        else -> read(i) == null
    }

    private val isElectric get() = Energy.valueOf(energy.value).isElectric

    private fun read(i: Item): Double? {
        val x = item(i).value.let { if (i.whole) numbers.parseWhole(it) else numbers.parse(it) }?.let { if (i.cm) it / 100 else it } ?: return null
        val y = if (i == Item.ODOMETER && saved.get<Boolean>("f_miles") == true) x * Format.MILE / 1000 else x
        return y.takeIf { it in i.from..i.to }
    }

    /** Null while something is missing or impossible. */
    fun profile(): CarProfile? {
        if (Item.entries.any(::error)) return null
        val d = CarProfile()
        return CarProfile(
            id = saved["f_id"] ?: 0, name = name.value.trim(), energy = Energy.valueOf(energy.value),
            massKg = read(Item.MASS) ?: d.massKg, dragAreaM2 = read(Item.DRAG) ?: d.dragAreaM2, powerKw = read(Item.POWER) ?: d.powerKw,
            displacementL = if (isElectric) 0.0 else read(Item.LITRES) ?: d.displacementL,
            officialPer100Km = read(Item.OFFICIAL), learnedFactor = saved["f_factor"] ?: 1.0, pricePerUnit = read(Item.PRICE) ?: d.pricePerUnit,
            widthM = read(Item.WIDTH) ?: d.widthM, lensToBumperM = read(Item.BUMPER) ?: d.lensToBumperM,
            lensOffsetM = (read(Item.OFFSET) ?: 0.0).let { if (offsetRight.value) it else 0.0 - it },
            plate = plate.value.trim(), odometerKm = read(Item.ODOMETER), paint = paint.value,
        )
    }
}
