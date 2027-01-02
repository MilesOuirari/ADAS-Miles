package com.adasmiles.contracts

import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.flowOf

enum class DrivePhase { IDLE, STARTING, DRIVING, DEMO, STOPPING }

/** Things that keep the app from working fully. The screens explain each one. */
enum class Problem {
    NO_CAMERA_PERMISSION, NO_LOCATION_PERMISSION, LOCATION_OFF, CAMERA_BUSY, CAMERA_FAILED,
    TOO_HOT, STORAGE_FULL, NO_GYROSCOPE, MODEL_FAILED, NOTIFICATIONS_OFF,
    /** The phone's own volume is down, so warnings cannot be heard although the driver wants them. */
    SOUND_OFF,
    /** The phone is too full for the large networks. A small one finds vehicles, but no traffic lights and no directions. */
    NETWORKS_MISSING,
}

data class DriveState(
    val phase: DrivePhase = DrivePhase.IDLE,
    val reading: Reading? = null,
    val trip: TripTotals = TripTotals(),
    /** Smoothed present use per 100 km (or per hour while standing); null = unknown. */
    val energyNow: Double? = null,
    val problems: Set<Problem> = emptySet(),
    /** Id of the trip that was just saved. */
    val finishedTrip: Long? = null,
    /** Seconds at the wheel without a rest; only set while the driver is reminded of a break. */
    val restAfterS: Double? = null,
    /** The car stands for so long that the camera rests. The drive goes on by itself when the car moves. */
    val waiting: Boolean = false,
    /** Own speed and turns come from the camera alone, see [Settings.cameraOnly]. */
    val cameraOnly: Boolean = false,
    /** What GPS says meanwhile, only to compare [m/s]; null = nothing fresh. */
    val gpsSpeed: Float? = null,
    /** Only while [Settings.offRoad] is on. */
    val offRoad: OffRoad? = null,
)

interface DriveController {
    val state: StateFlow<DriveState>
    fun start()
    fun startDemo()
    fun stop()
    fun recalibrate()
    /** Saves the last seconds of video, only while [Settings.incidentVideo] is on. */
    fun saveIncident()
    fun finishedTripSeen()
}

interface TripRepository {
    val trips: Flow<List<TripRecord>>
    /** Every trip as the logbook knows it now. Also those that were deleted, because their lines stay. */
    val logbook: Flow<List<LogbookTrip>> get() = flowOf(emptyList())
    fun trip(id: Long): Flow<TripRecord?>
    suspend fun points(id: Long): List<TripPoint>
    /** Changes to purpose, details and note. Earlier versions stay in the logbook history. */
    suspend fun edit(id: Long, purpose: TripPurpose, business: BusinessDetails, note: String)
    suspend fun delete(id: Long)
    suspend fun deleteAll()
    /** Returns a content address that other apps may read, or null on error. */
    suspend fun exportLogbook(carId: Long, fromMillis: Long, toMillis: Long, format: ExportFormat): String?
    suspend fun shareReplay(id: Long, keepPlaces: Boolean): String?
}

enum class ExportFormat { PDF, CSV }

interface CarRepository {
    val cars: Flow<List<CarProfile>>
    val active: StateFlow<CarProfile>
    /** Deleted cars that still have trips: only they know its fuel and price. */
    val removed: Flow<List<CarProfile>> get() = flowOf(emptyList())
    fun fillUps(carId: Long): Flow<List<FillUp>>
    suspend fun save(car: CarProfile): Long
    suspend fun delete(id: Long)
    suspend fun choose(id: Long)
    /** Also teaches the consumption model when two full fill-ups are known. */
    suspend fun addFillUp(fillUp: FillUp)
    suspend fun deleteFillUp(id: Long)
}

enum class Look { AUTO, DAY, NIGHT }
enum class ViewMode { CHASE, TOP, DRIVER, CAMERA }

data class Settings(
    val onboardingDone: Boolean = false,
    val acceptedTermsVersion: Int = 0,
    val sound: Boolean = true, val vibration: Boolean = true, val volume: Float = 1f,
    val warnClosingIn: Boolean = true, val warnTooClose: Boolean = true, val warnPerson: Boolean = true,
    val warnSpeeding: Boolean = true, val warnLaneDrift: Boolean = false, val warnLeadMoved: Boolean = true,
    /** 0.7 later, 1 normal, 1.3 earlier. */
    val sensitivity: Float = 1f,
    /** Above the limit before a warning. */
    val speedMarginKmh: Int = 5,
    val look: Look = Look.AUTO, val view: ViewMode = ViewMode.CHASE,
    val miles: Boolean = false, val currency: String = "EUR",
    val recordTrips: Boolean = true, val keepReplayDays: Int = 90,
    /** Off by default because of German privacy law. */
    val incidentVideo: Boolean = false,
    val savePlaces: Boolean = true,
    /** Bluetooth address of the car; empty = no automatic start. */
    val autoStartDevice: String = "",
    val headUpFlipped: Boolean = true, val headUpBrightness: Float = 1f,
    val powerSaving: Boolean = false,
    /** Junctions, traffic lights, houses and trees around the car: seen by the camera and shown. */
    val surroundings: Boolean = true,
    val showDiagnostics: Boolean = false,
    /** After two hours at the wheel, at night after one and a half. */
    val remindBreak: Boolean = true,
    /** Send speed, limit and warnings to a second phone on the dashboard. */
    val secondPhone: Boolean = false,
    /** On the second phone: Bluetooth address of the phone in the holder; empty = none chosen yet. */
    val holderPhone: String = "",
    /** For testing the vision: GPS and motion sensors have no part in speed, distances and warnings. */
    val cameraOnly: Boolean = false,
    /** Tilt meter, way back and ground ahead instead of lanes and limits. Never together with [cameraOnly]. */
    val offRoad: Boolean = false,
    /** The driver's own limits of the tilt meter in degrees, 5 to 45. */
    val tiltSideLimit: Int = 25, val tiltNoseLimit: Int = 30,
    /** The driver has read what the off-road mode can do and what it cannot. */
    val offRoadNoticeSeen: Boolean = false,
)

interface SettingsRepository {
    val settings: StateFlow<Settings>
    suspend fun update(change: (Settings) -> Settings)
}

enum class ProKind { TRIAL, FREE, SUBSCRIBED, PASS, UNKNOWN }

/** Basic collision warning, speed and 3D view stay free for ever. */
enum class ProFeature { SPEED_LIMITS, TRIP_COST, REPLAY, LOGBOOK_EXPORT, HEAD_UP, COACH, PAINTS, CLOSING_IN_PREDICTION }

data class ProStatus(val kind: ProKind = ProKind.UNKNOWN, val daysLeft: Int = 0) {
    fun has(feature: ProFeature) = kind != ProKind.FREE
}

enum class ProOffer { MONTHLY, YEARLY, HOLIDAY_PASS }
data class ProPrice(val offer: ProOffer, val price: String)
enum class PurchaseResult { DONE, CANCELLED, PENDING, UNAVAILABLE, FAILED }

interface ProAccess {
    val status: StateFlow<ProStatus>
    /** Empty while the store cannot be reached. Prices always come from the store. */
    val prices: StateFlow<List<ProPrice>>
    /** `activity` is an android.app.Activity. */
    suspend fun buy(activity: Any, offer: ProOffer): PurchaseResult
    suspend fun restore(): Boolean
}

/** Hands the route over to an installed map app; ours continues in a small window. */
interface Navigation {
    /** False if no suitable app is installed. */
    fun navigateTo(destination: String): Boolean
}
