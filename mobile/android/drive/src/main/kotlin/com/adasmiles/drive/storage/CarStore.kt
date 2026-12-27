package com.adasmiles.drive.storage

import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.CarRepository
import com.adasmiles.contracts.FillUp
import com.adasmiles.trip.FuelLearning
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn

internal class CarStore(
    private val dao: CarDao, private val trips: TripDao, scope: CoroutineScope,
    /** For a drive before the driver entered a car. */
    private val defaultName: String,
    private val clock: () -> Long = System::currentTimeMillis,
) : CarRepository {
    override val cars: Flow<List<CarProfile>> = dao.all().map { list -> list.map { it.toProfile() } }
    override val active: StateFlow<CarProfile> = dao.active().map { it?.toProfile() ?: CarProfile() }
        .stateIn(scope, SharingStarted.Eagerly, CarProfile())

    override val removed: Flow<List<CarProfile>> = dao.removed().map { list -> list.map { it.toProfile() } }

    override fun fillUps(carId: Long): Flow<List<FillUp>> = dao.fillUps(carId).map { list -> list.map { it.toFillUp() } }

    override suspend fun save(car: CarProfile): Long {
        val chosen = dao.get(car.id)?.chosenMillis ?: 0
        val inserted = dao.put(car.toRow(chosen))
        return if (inserted > 0) inserted else car.id
    }

    /** Trips and logbook of the car stay. Its trips still need to know what it runs on. */
    override suspend fun delete(id: Long) {
        dao.deleteFillUps(id)
        if (trips.hasTrips(id)) dao.remove(id) else dao.delete(id)
    }

    override suspend fun choose(id: Long) = dao.choose(id, clock())

    /** Like [active], but asks the database: right after the start of the app the flow does not know the car yet. */
    suspend fun chosen(): CarProfile = dao.active().first()?.toProfile() ?: CarProfile()

    /** The car of a new trip: always one that exists, so every trip belongs to a car. */
    suspend fun forTrip(): CarProfile {
        val car = chosen()
        return if (car.id != 0L) car else car.copy(name = defaultName).let { it.copy(id = save(it)) }
    }

    override suspend fun addFillUp(fillUp: FillUp) {
        dao.put(fillUp.toRow())
        val all = dao.fillUpsNow(fillUp.carId)
        val newest = all.lastOrNull() ?: return
        // Only the latest one says something about today; older ones may be entered later.
        if (newest.timeMillis == fillUp.timeMillis) {
            if (fillUp.pricePerUnit > 0) dao.setPrice(fillUp.carId, fillUp.pricePerUnit)
            val drivenSince = trips.ofCar(fillUp.carId).any { it.endMillis > fillUp.timeMillis }
            fillUp.odometerKm?.takeIf { it > 0 && !drivenSince }?.let { dao.setOdometer(fillUp.carId, it) }
        }
        learn(fillUp.carId)
    }

    override suspend fun deleteFillUp(id: Long) {
        val old = dao.fillUp(id) ?: return
        dao.deleteFillUp(id)
        learn(old.carId)
    }

    private suspend fun learn(carId: Long) {
        val car = dao.get(carId)?.toProfile() ?: return
        val factor = FuelLearning.learn(car, dao.fillUpsNow(carId).map { it.toFillUp() }, trips.ofCar(carId).map { it.toRecord() })
        if (factor.isFinite() && factor > 0 && factor != car.learnedFactor) dao.setLearned(carId, factor)
    }
}
