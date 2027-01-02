package com.adasmiles.drive

import android.app.ActivityManager
import android.location.LocationManager
import android.util.Log
import androidx.core.location.LocationManagerCompat
import com.adasmiles.contracts.DriveController
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.drive.alerts.Alerts
import com.adasmiles.drive.camera.CameraPicture
import com.adasmiles.drive.comeback.Comeback
import com.adasmiles.drive.offroad.OffRoadSession
import com.adasmiles.drive.storage.CarStore
import com.adasmiles.engine.Source
import com.adasmiles.trip.TripMeter
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.time.ZoneId

/** What the 3D view draws right now, with the clock that belongs to it. */
class LiveScene internal constructor(val source: Source, private val now: () -> Double) {
    fun seconds(): Double = now()
}

/**
 * Starts and ends drives. One thing at a time: IDLE -> STARTING -> DRIVING -> STOPPING -> IDLE,
 * or IDLE -> DEMO -> IDLE. Calls that make no sense in the present phase are ignored.
 */
internal class DriveControl(
    private val parts: DriveParts,
    private val stores: DriveStores,
    private val cars: CarStore,
    private val scope: CoroutineScope,
    private val picture: CameraPicture,
    private val visible: () -> Boolean = ::appVisible,
    private val onCritical: (Reading) -> Unit = {},
    private val comeback: Comeback = Comeback(parts.context, scope),
) : DriveController {
    private val context = parts.context
    private val permissions = Permissions(context)
    private val stateFlow = MutableStateFlow(DriveState())
    override val state: StateFlow<DriveState> get() = stateFlow
    private val sceneFlow = MutableStateFlow<LiveScene?>(null)
    val scene: StateFlow<LiveScene?> get() = sceneFlow

    /** Steps of starting and stopping never overlap. */
    private val steps = Mutex()
    @Volatile private var session: DriveSession? = null
    @Volatile private var service: DriveService? = null
    @Volatile private var demo: Demo? = null
    /** What the notification says; guarded by [notice], so the older of two texts never comes last. */
    private var shown = Notifications.Drive.RUNNING
    private val notice = Any()
    /** This drive goes on after a crash. */
    @Volatile private var cutOff = false
    /** Readings in a row in which the camera saw nothing. */
    private var blind = 0

    /** Written into [stateFlow] only through here, so nothing late from an old drive appears. */
    private inline fun phase(from: Set<DrivePhase>, to: DrivePhase, change: (DriveState) -> DriveState = { it }): Boolean {
        while (true) {
            val now = stateFlow.value
            if (now.phase !in from) return false
            if (stateFlow.compareAndSet(now, change(now).copy(phase = to))) return true
        }
    }

    override fun start() {
        refresh()
        if (stateFlow.value.phase == DrivePhase.DEMO) { scope.launch { endDemo(); start() }; return }
        // Without any of the two there is nothing to measure; the screen shows the problems.
        if (!permissions.granted(Permission.CAMERA) && !permissions.granted(Permission.LOCATION)) return
        // Android allows camera and location in the background only if the drive began on the screen.
        if (!visible()) { Log.e("miles", "start refused: app is not visible"); return }
        if (!phase(setOf(DrivePhase.IDLE), DrivePhase.STARTING) { DriveState(problems = it.problems) }) return
        stores.notifications.hideOffer()
        if (!DriveService.start(context)) serviceRefused()
    }

    /** The process of a drive has died a moment ago. */
    fun wasCutOff() = comeback.due()

    /**
     * The drive goes on. For its rest the networks stay on the processor: a chip whose driver has just crashed must not
     * do that a second time, because after two crashes within two minutes Android does not start the app again.
     */
    fun comeBack(s: DriveService) {
        if (!phase(setOf(DrivePhase.IDLE), DrivePhase.STARTING) { DriveState(problems = it.problems) }) return
        Log.e("miles", "the drive goes on after a crash")
        cutOff = true
        parts.careful(true)
        serviceReady(s)
    }

    /** The service runs in the foreground: camera and GPS may be opened. */
    fun serviceReady(s: DriveService) {
        service = s
        if (session != null || stateFlow.value.phase != DrivePhase.STARTING) {
            // A start that was cancelled before the service came up.
            if (session == null && stateFlow.value.phase == DrivePhase.IDLE) s.finish()
            return
        }
        scope.launch {
            steps.withLock {
                // Also if the driver was faster than Android and began again by himself.
                val goesOn = cutOff || comeback.due()
                val drive = DriveSession(parts, stores, cars.forTrip(), scope, s, picture, ::moment, ::parked, onCritical, goesOn)
                session = drive
                comeback.begin(cutOff)
                blind = 0                                  // what the last drive did not see says nothing about this one
                drive.engine.scene?.let { sceneFlow.value = LiveScene(it, parts::seconds) }
                try {
                    drive.open()
                    if (phase(setOf(DrivePhase.STARTING), DrivePhase.DRIVING) && cutOff) stores.notifications.showBack()
                } catch (e: RuntimeException) {
                    Log.e("miles", "the drive could not begin", e)
                    stop()
                }
            }
        }
    }

    fun serviceRefused() { phase(setOf(DrivePhase.STARTING), DrivePhase.IDLE) }

    /** The system took the service away, for example because a permission was withdrawn. */
    fun serviceGone(s: DriveService) {
        if (service !== s) return
        service = null
        if (session != null) stop()
    }

    private fun moment(m: Moment) {
        stateFlow.update {
            if (it.phase != DrivePhase.DRIVING && it.phase != DrivePhase.STARTING) it
            else it.copy(reading = m.reading, trip = m.totals, energyNow = m.energyNow, problems = m.problems, restAfterS = m.restAfterS, waiting = m.waiting, cameraOnly = m.cameraOnly, gpsSpeed = m.gpsSpeed, offRoad = m.offRoad)
        }
        comeback.alive()
        blind = if (m.reading?.sight == Sight.BLIND && !m.waiting) blind + 1 else 0
        val what = when {
            !m.plan.camera -> Notifications.Drive.TOO_HOT
            m.waiting -> Notifications.Drive.WAITING
            !permissions.granted(Permission.CAMERA) -> Notifications.Drive.NO_CAMERA
            m.problems.any { it in NO_WARNINGS } -> Notifications.Drive.NO_WARNINGS
            blind > BLIND_MOMENTS -> Notifications.Drive.BLIND
            m.offRoad?.recorder?.mode == RecorderMode.RUNNING -> Notifications.Drive.RECORDING
            else -> Notifications.Drive.RUNNING
        }
        // The last step of a drive may still be on its way when it is already being saved.
        synchronized(notice) { if (what != shown && shown != Notifications.Drive.SAVING) { shown = what; stores.notifications.update(what) } }
    }

    override fun stop() { end(parked = false) }
    private fun parked(leftCar: Boolean) { end(parked = true, tell = !leftCar) }

    private fun end(parked: Boolean, tell: Boolean = false) {
        if (stateFlow.value.phase == DrivePhase.DEMO) { scope.launch { endDemo() }; return }
        if (!phase(setOf(DrivePhase.STARTING, DrivePhase.DRIVING), DrivePhase.STOPPING) { it.copy(reading = null, waiting = false) }) return
        comeback.end()
        scope.launch {
            val (drive, trip) = steps.withLock {
                val drive = session
                synchronized(notice) { shown = Notifications.Drive.SAVING; if (service != null) stores.notifications.update(shown) }
                sceneFlow.value = null
                val trip = try { drive?.close(parked) } catch (e: RuntimeException) {
                    // What was saved last is recovered at the next start of the app.
                    Log.e("miles", "the drive did not end cleanly", e)
                    null
                }
                session = null
                comeback.end()                             // once more: the drive may have begun while it was already to end
                if (cutOff) { cutOff = false; parts.careful(false) }
                synchronized(notice) { shown = Notifications.Drive.RUNNING }
                if (tell) stores.notifications.showEnded()
                phase(setOf(DrivePhase.STOPPING), DrivePhase.IDLE) { DriveState(finishedTrip = trip, problems = standing()) }
                drive to trip
            }
            try {
                // The service stays until the addresses are found: afterwards Android may freeze the app.
                if (trip != null) stores.trips.complete(trip, stores.settings.value.savePlaces)
            } finally {
                drive?.release()
                // A new drive may have begun in the meantime and uses the same service.
                if (stateFlow.value.phase == DrivePhase.IDLE) service?.finish()
            }
        }
    }

    // Demo: runs only while the app is on the screen and needs no service

    private class Demo(val source: LiveSource, val job: Job, val meter: TripMeter, val alerts: Alerts, val car: Long, val startMillis: Long)

    override fun startDemo() {
        if (!phase(setOf(DrivePhase.IDLE), DrivePhase.DEMO) { DriveState(problems = it.problems) }) return
        scope.launch {
            steps.withLock {
                val source = parts.demo()
                val began = parts.seconds()
                val car = cars.active.value
                val meter = TripMeter(car)
                val alerts = Alerts(parts.speaker()).apply { open() }
                val job = scope.launch {
                    while (isActive) {
                        val r = source.reading(parts.seconds() - began)
                        if (r != null) {
                            alerts.offer(r.alert, stores.settings.value, r.time)
                            synchronized(meter) { meter.add(r, parts.millis()) }
                        }
                        stateFlow.update {
                            if (it.phase == DrivePhase.DEMO) it.copy(reading = r, trip = meter.totals, energyNow = meter.energyNow) else it
                        }
                        parts.pause(100)
                    }
                }
                demo = Demo(source, job, meter, alerts, car.id, parts.millis())
                source.scene?.let { sceneFlow.value = LiveScene(it) { parts.seconds() - began } }
            }
        }
    }

    private suspend fun endDemo() = steps.withLock {
        val d = demo ?: return@withLock
        demo = null
        phase(setOf(DrivePhase.DEMO), DrivePhase.STOPPING) { it.copy(reading = null) }
        sceneFlow.value = null
        d.job.cancelAndJoin()
        d.alerts.close()
        d.source.close()
        val totals = d.meter.totals
        val trip = if (totals.distanceM < DEMO_WORTH_M) null else stores.trips.saveDemo(
            TripRecord(carId = d.car, startMillis = d.startMillis, endMillis = parts.millis(), zoneId = ZoneId.systemDefault().id, totals = totals, demo = true),
            d.meter.points(),
        )
        phase(setOf(DrivePhase.STOPPING), DrivePhase.IDLE) { DriveState(finishedTrip = trip, problems = it.problems) }
    }

    // The rest

    /** The app came to the screen: permissions and switches may have changed. */
    fun refresh() {
        stateFlow.update { if (it.phase == DrivePhase.IDLE || it.phase == DrivePhase.DEMO) it.copy(problems = standing()) else it }
        val s = service ?: return
        if (session == null) return
        synchronized(notice) { s.goForeground(stores.notifications.drive(shown)) }
        session?.permissionsChanged()
    }

    /** The app left the screen; a drive goes on, a demo does not. */
    fun hidden() { if (stateFlow.value.phase == DrivePhase.DEMO) stop() }

    /** What can be known before a drive; everything else shows with its first seconds. */
    private fun standing() = DriveSession.standingProblems(
        permissions, LocationManagerCompat.isLocationEnabled(context.getSystemService(LocationManager::class.java)), stores.notifications.allowed,
    ) + setOfNotNull(
        Problem.STORAGE_FULL.takeIf { stores.settings.value.recordTrips && !stores.tripFiles.roomToStart },
        Problem.NETWORKS_MISSING.takeIf { parts.networksMissing() },
    )

    override fun recalibrate() { session?.recalibrate() }
    /** Of the drive that runs. */
    val offRoad: OffRoadSession? get() = session?.offRoad
    override fun saveIncident() { session?.saveIncident() }
    override fun finishedTripSeen() { stateFlow.update { it.copy(finishedTrip = null) } }

    private companion object {
        const val DEMO_WORTH_M = 500.0
        /** Five seconds: a tunnel mouth or a wiper is no news. */
        const val BLIND_MOMENTS = 50
        val NO_WARNINGS = setOf(Problem.CAMERA_BUSY, Problem.CAMERA_FAILED, Problem.MODEL_FAILED)

        fun appVisible(): Boolean = ActivityManager.RunningAppProcessInfo().let {
            ActivityManager.getMyMemoryState(it)
            it.importance <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_VISIBLE
        }
    }
}
