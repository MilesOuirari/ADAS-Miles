package com.adasmiles.contracts

enum class Energy { PETROL, DIESEL, HYBRID, LPG, ELECTRIC }

/** Unit of [CarProfile.energy]: litres, or kilowatt hours for electric cars. */
val Energy.isElectric get() = this == Energy.ELECTRIC

data class CarProfile(
    val id: Long = 0,
    val name: String = "",
    val energy: Energy = Energy.PETROL,
    val massKg: Double = 1400.0,
    /** Drag coefficient times front area. */
    val dragAreaM2: Double = 0.68,
    val powerKw: Double = 85.0,
    /** Litres; 0 for electric cars. */
    val displacementL: Double = 1.4,
    /** Combined value from the papers per 100 km; null = unknown. */
    val officialPer100Km: Double? = null,
    /** Learned from real fill-ups: real use divided by model. */
    val learnedFactor: Double = 1.0,
    val pricePerUnit: Double = 1.75,
    val widthM: Double = 1.80,
    val lensToBumperM: Double = 1.70,
    val lensOffsetM: Double = 0.0,
    val plate: String = "",
    val odometerKm: Double? = null,
    val paint: Int = 0,
)

data class FillUp(
    val id: Long = 0, val carId: Long, val timeMillis: Long,
    val amount: Double, val pricePerUnit: Double,
    /** Tank filled to the top: only full-to-full intervals teach the model. */
    val full: Boolean, val odometerKm: Double?,
)

enum class TripPurpose { OPEN, PRIVATE, BUSINESS, COMMUTE, PRACTICE }

/** Entries a tax office expects for a business trip. */
data class BusinessDetails(val destination: String = "", val reason: String = "", val partner: String = "", val detour: String = "")

data class TripTotals(
    val distanceM: Double = 0.0, val drivingS: Double = 0.0, val standingS: Double = 0.0,
    val energy: Double = 0.0, val idleEnergy: Double = 0.0, val cost: Double = 0.0, val co2Kg: Double = 0.0,
    val climbM: Double = 0.0, val maxSpeed: Double = 0.0,
    val hardBrakes: Int = 0, val hardStarts: Int = 0, val hardCorners: Int = 0,
    val speedingS: Double = 0.0, val limitKnownS: Double = 0.0,
    val closeFollowingS: Double = 0.0, val followingS: Double = 0.0,
    val nightS: Double = 0.0,
    val alerts: Map<AlertKind, Int> = emptyMap(),
    /** Share of the distance with a usable GPS or bridged signal, 0..1. */
    val coverage: Double = 1.0,
    /** Part of [distanceM] driven at more than 80 km/h for a longer time. */
    val motorwayM: Double = 0.0,
    /** Energy a calmer way of driving would have saved on this trip, by kind of tip. */
    val avoidable: Map<TipKind, Double> = emptyMap(),
    /** [CarProfile.learnedFactor] that is part of [energy]; null = not recorded. */
    val learnedFactor: Double? = null,
) {
    val averageSpeed get() = if (drivingS + standingS > 0) distanceM / (drivingS + standingS) else 0.0
    val per100Km get() = if (distanceM > 500) energy / distanceM * 100_000 else null
}

data class TripRecord(
    val id: Long = 0, val carId: Long,
    val startMillis: Long, val endMillis: Long, val zoneId: String,
    val totals: TripTotals,
    val startLat: Double? = null, val startLon: Double? = null,
    val endLat: Double? = null, val endLon: Double? = null,
    val startPlace: String = "", val endPlace: String = "",
    val odometerStartKm: Double? = null, val odometerEndKm: Double? = null,
    val purpose: TripPurpose = TripPurpose.OPEN,
    val business: BusinessDetails = BusinessDetails(),
    val note: String = "",
    /** Recording for the 3D replay; null once deleted. */
    val file: String? = null,
    val demo: Boolean = false,
)

/** A trip with the car it was driven with, both as written in the logbook. What the logbook does not hold is empty. */
data class LogbookTrip(val trip: TripRecord, val car: CarProfile)

/** Coloured sections of the trip and its diagrams. */
data class TripPoint(val t: Float, val distanceM: Float, val speed: Float, val energyPer100Km: Float?, val limitKmh: Int, val altitude: Float?)

enum class TipKind {
    KEEP_DISTANCE, BRAKE_EARLIER, START_GENTLY, SLOW_IN_CORNERS, WATCH_LIMIT, LOWER_TOP_SPEED, SWITCH_OFF_ENGINE, WELL_DONE
}

/** `value` and `saving` are filled in to the translated text (saving in currency per 100 km, may be null). */
data class Tip(val kind: TipKind, val value: Double, val saving: Double? = null)

/** 0..100 each. A part without enough data is [UNKNOWN] and stays empty on the screen. */
data class DriveScore(val total: Int, val distance: Int, val smooth: Int, val limits: Int, val economy: Int) {
    companion object { const val UNKNOWN = -1 }
}
