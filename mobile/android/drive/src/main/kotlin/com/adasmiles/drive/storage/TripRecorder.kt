package com.adasmiles.drive.storage

import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.trip.TripMeter

/**
 * The trip that is being driven: sums it up and keeps the database so fresh that a crash costs
 * only seconds. [add] belongs to one thread; saving may happen on another.
 */
internal class TripRecorder(
    private val store: TripStore,
    private val car: CarProfile,
    /** False = the driver does not want trips to be stored: only the live values are worked out. */
    private val keep: Boolean,
    private val savePlaces: Boolean,
    private val startMillis: Long,
    private val zoneId: String,
) {
    @Volatile private var meter = TripMeter(car)
    private var id = 0L
    private var file: String? = null
    private var firstTime = -1.0
    private var start: Pair<Double, Double>? = null
    private var end: Pair<Double, Double>? = null

    /** State when the car last moved: a drive that ends by itself ended there. */
    private class Halt(val totals: TripTotals, val millis: Long, val seconds: Double, val end: Pair<Double, Double>?)
    private var halt: Halt? = null
    private var lastMillis = startMillis
    private var lastTime = 0.0

    val totals: TripTotals @Synchronized get() = meter.totals
    val energyNow: Double? @Synchronized get() = meter.energyNow
    val tripId: Long? get() = id.takeIf { it != 0L }

    /** `file` = name of the recording, or null without one. */
    suspend fun begin(file: String?) {
        this.file = file
        meter = TripMeter(car, store.restHours(car.id, startMillis))
        if (keep) id = store.begin(record(TripTotals(), startMillis, null))
    }

    @Synchronized fun add(r: Reading, millis: Long) {
        if (firstTime < 0) firstTime = r.time
        meter.add(r, millis)
        lastMillis = millis
        lastTime = r.time
        val lat = r.latitude
        val lon = r.longitude
        if (r.gpsOk && lat != null && lon != null) {
            end = lat to lon
            if (start == null) start = end
        }
    }

    /** The car is moving right now. */
    @Synchronized fun moved() { halt = Halt(meter.totals, lastMillis, lastTime, end) }

    suspend fun save() {
        if (id == 0L) return
        val (trip, points) = snapshot(null)
        store.save(trip, points, open = true)
    }

    /** Returns the id of the trip, or null if it was too short or not wanted. `parked` = ended by itself. */
    suspend fun finish(parked: Boolean): Long? {
        if (id == 0L) return null
        val (trip, points) = snapshot(if (parked) synchronized(this) { halt } else null)
        if (trip.totals.distanceM < TripStore.MIN_DISTANCE_M) {
            store.discard(id)
            return null
        }
        if (!savePlaces) store.forgetPlaces(file)
        return id.takeIf { store.save(trip, points, open = false) }
    }

    /** The recording cannot go on, for example because the storage is full. What exists stays. */
    fun lostFile() { file = null }

    @Synchronized private fun snapshot(at: Halt?): Pair<TripRecord, List<TripPoint>> {
        val points = meter.points()
        if (at == null) return record(meter.totals, lastMillis, end) to points
        val seconds = (at.seconds - firstTime).toFloat()
        return record(at.totals, at.millis, at.end) to points.filter { it.t <= seconds }
    }

    private fun record(t: TripTotals, millis: Long, to: Pair<Double, Double>?) = TripRecord(
        id = id, carId = car.id, startMillis = startMillis, endMillis = millis, zoneId = zoneId, totals = t,
        startLat = start?.first?.takeIf { savePlaces }, startLon = start?.second?.takeIf { savePlaces },
        endLat = to?.first?.takeIf { savePlaces }, endLon = to?.second?.takeIf { savePlaces },
        odometerStartKm = car.odometerKm, odometerEndKm = car.odometerKm?.let { it + t.distanceM / 1000 },
        file = file,
    )
}
