package com.adasmiles.drive

import android.content.Context
import android.database.sqlite.SQLiteException
import android.hardware.display.DisplayManager
import android.os.Build
import android.os.PowerManager
import android.os.SystemClock
import android.util.Log
import android.view.Display
import androidx.lifecycle.LifecycleOwner
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.TripTotals
import com.adasmiles.drive.alerts.Alerts
import com.adasmiles.drive.alerts.PhoneSpeaker
import com.adasmiles.drive.alerts.Speaker
import com.adasmiles.drive.alerts.Tone
import com.adasmiles.drive.alerts.ToneMaker
import com.adasmiles.drive.alerts.alertFor
import com.adasmiles.drive.camera.CameraFeed
import com.adasmiles.drive.camera.CameraPicture
import com.adasmiles.drive.camera.Frame
import com.adasmiles.drive.camera.FrameTap
import com.adasmiles.drive.camera.RoadCamera
import com.adasmiles.drive.car.CarBluetooth
import com.adasmiles.drive.chips.ChipHost
import com.adasmiles.drive.chips.roomForChips
import com.adasmiles.drive.heat.HeatGuard
import com.adasmiles.drive.heat.HeatPlan
import com.adasmiles.drive.heat.PhoneState
import com.adasmiles.drive.incident.ChipEncoder
import com.adasmiles.drive.incident.IncidentRecorder
import com.adasmiles.drive.incident.Incidents
import com.adasmiles.drive.incident.VideoEncoder
import com.adasmiles.drive.models.DetectorChoice
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.drive.models.ModelStore
import com.adasmiles.drive.offroad.OffRoadParts
import com.adasmiles.drive.offroad.OffRoadRecorder
import com.adasmiles.drive.offroad.OffRoadSession
import com.adasmiles.drive.offroad.RecordingInfo
import com.adasmiles.drive.offroad.TiltTone
import com.adasmiles.drive.offroad.WayFile
import com.adasmiles.drive.sensors.Fix
import com.adasmiles.drive.sensors.GpsFeed
import com.adasmiles.drive.sensors.MountTurn
import com.adasmiles.drive.sensors.SensorHub
import com.adasmiles.drive.sensors.YawFromGps
import com.adasmiles.drive.storage.TripFiles
import com.adasmiles.drive.storage.TripRecorder
import com.adasmiles.drive.storage.TripStore
import com.adasmiles.engine.DriveNets
import com.adasmiles.engine.Networks
import com.adasmiles.trip.BreakWatch
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import java.io.File
import java.time.Instant
import java.time.ZoneId
import java.util.concurrent.atomic.AtomicBoolean

/** Everything a drive needs from the phone. Tests replace what does not exist on a desktop. */
internal class DriveParts(
    val context: Context,
    /** Of one drive. It writes into the folders that the list of recordings watches. */
    val recorder: () -> OffRoadRecorder,
    val engine: () -> LiveEngine = { NativeEngine() },
    val demo: () -> LiveSource = { DemoSource() },
    val camera: (LifecycleOwner, MountTurn, (Frame) -> Unit) -> RoadCamera = { owner, turn, onFrame -> CameraFeed(context, owner, turn, onFrame) },
    val speaker: () -> Speaker = { PhoneSpeaker(context) },
    val encoder: (Int, Int) -> VideoEncoder = ::ChipEncoder,
    val models: () -> ModelPaths = ModelStore(context)::prepare,
    /** Whether [models] left some out because the phone is full. */
    val networksMissing: () -> Boolean = { false },
    /** Milliseconds for one pass of a network on its best chip; null = not tried yet. */
    val measured: (String) -> Float? = { path -> Networks.results(path).find { it.chosen }?.ms },
    /** Networks that open from now on use the processor only. */
    val careful: (Boolean) -> Unit = Networks::careful,
    val nanos: () -> Long = SystemClock::elapsedRealtimeNanos,
    val millis: () -> Long = System::currentTimeMillis,
    val pause: suspend (Long) -> Unit = ::delay,
) {
    fun seconds() = nanos() * 1e-9
}

/** Stores a drive writes to. */
internal class DriveStores(
    val trips: TripStore, val tripFiles: TripFiles, val incidents: Incidents, val memory: PhoneMemory, val settings: StateFlow<Settings>,
    val notifications: Notifications,
    val way: WayFile = WayFile(File(tripFiles.folder.parentFile, "way")),
)

/** What a drive tells its surroundings ten times per second, twice while it waits. */
internal class Moment(
    val reading: Reading?, val totals: TripTotals, val energyNow: Double?, val problems: Set<Problem>, val plan: HeatPlan, val restAfterS: Double?, val waiting: Boolean,
    val cameraOnly: Boolean, val gpsSpeed: Float?, val offRoad: OffRoad?,
)

/**
 * One live drive from start to end. Threads: camera pictures are analysed on the vision thread,
 * sensors push from their own, everything else happens in [tick], 20 times per second.
 */
internal class DriveSession(
    private val parts: DriveParts,
    private val stores: DriveStores,
    private val car: CarProfile,
    private val scope: CoroutineScope,
    private val owner: LifecycleOwner,
    private val picture: CameraPicture,
    private val onMoment: (Moment) -> Unit,
    /** The drive is over although nobody pressed the button. */
    private val onParked: (leftCar: Boolean) -> Unit,
    /** Called with every reading that holds a critical warning, on the thread that found it. Must not wait. */
    private val onCritical: (Reading) -> Unit = {},
    /** The app went down in the middle of a drive, and this is the rest of it. */
    goesOn: Boolean = false,
) {
    private val context = parts.context
    val engine: LiveEngine = parts.engine()
    private val permissions = Permissions(context)
    private val turn = MountTurn(displayTurn(context))
    private val sensors = SensorHub(context, turn, engine, ::turned)
    val offRoad = OffRoadSession(
        OffRoadParts(engine.offRoad, parts.recorder(), stores.way, stores.memory, ::recordingInfo, parts.nanos, parts.millis), car.id, turn, scope, goesOn, ::feedOffRoad,
    )
    private val yaw = YawFromGps()
    private val gps = GpsFeed(context) { f ->
        lastFix = f
        engine.gps(f.nanos, f.lat, f.lon, f.altitude, f.speed, f.heading, f.accuracy, f.speedAccuracy)
        if (!sensors.hasGyroscope) sensors.substituteYaw(yaw.update(f))
        offRoad.gps(f)
    }
    private val alerts = Alerts(parts.speaker())
    private val phone = PhoneState(context)
    private val heat = HeatGuard()
    private val parked = ParkedWatch()
    private val incident = IncidentTrigger()
    private val video = IncidentRecorder(stores.incidents::newFile, onSaved = { file, seconds ->
        scope.launch { stores.incidents.add(file, seconds); stores.notifications.showIncidentSaved() }
    }, encoders = parts.encoder)
    private val camera = parts.camera(owner, turn, ::analyse)
    private val taps: List<FrameTap> = listOf(picture.tap, video)
    private val wake = context.getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "adasmiles:drive")
        .apply { setReferenceCounted(false) }

    private val wallStart = parts.millis()
    private val settings get() = stores.settings.value
    private val recorder = TripRecorder(stores.trips, car, settings.recordTrips, settings.savePlaces, wallStart, ZoneId.systemDefault().id)
    private var jobs = emptyList<Job>()
    private val saving = AtomicBoolean()

    @Volatile private var carGone = false
    @Volatile private var modelFailed = false
    @Volatile private var storageFull = false
    @Volatile private var cameraOpen = false
    @Volatile private var started = false
    @Volatile private var stumbled = false
    @Volatile private var last = LastDrive()
    /** Own speed and turns come from the camera alone. GPS and motion sensors only note the way and notice a parked car. */
    @Volatile private var cameraOnly = false
    @Volatile private var eyeFailed = false
    @Volatile private var lastFix: Fix? = null
    private var road = ""
    private var ground = ""
    private var detector: Int? = null

    // Only used by tick()
    private var count = 0L
    private var problems = emptySet<Problem>()
    private var latency: Float? = null
    /** Seconds in every tier. Low power use is a wish of the driver and says nothing about the phone. */
    private val tiers = IntArray(3)
    private var breaks = BreakWatch()
    private val tilt = TiltTone()
    private var lastSecond: Double? = null
    private var restAfterS: Double? = null
    private var restUntil = 0.0
    /** The car stands for long: only the sensors that notice when it moves go on. */
    private var waiting = false
    private val pace get() = if (waiting) WAITING_PACE else 1L

    /** Loads the models and opens all sources. Takes a few seconds. */
    suspend fun open() {
        wake.acquire(WAKE_MS)
        last = stores.memory.read()
        engine.configure(car, settings)
        restorePose()
        phone.start()
        sensors.start()
        gps.start()
        alerts.open()
        video.open()
        beginTrip()
        breaks = BreakWatch(BreakWatch.carried(stores.trips.trips.first(), wallStart))
        loadModels()
        started = true
        jobs = listOf(
            scope.launch { while (isActive) { carefully { tick() }; parts.pause(TICK_MS * pace) } },
            scope.launch { stores.settings.collect { engine.configure(car, it) } },
            scope.launch(Dispatchers.IO) { stores.settings.map { it.cameraOnly to it.offRoad }.distinctUntilChanged().collect { (eye, rough) -> useModes(eye, rough) } },
            scope.launch {
                CarBluetooth.changes.collect { e ->
                    if (e.address.equals(settings.autoStartDevice, ignoreCase = true)) carGone = !e.connected
                }
            },
        )
    }

    /** The engine checks an old mounting again; one from another car or position would only mislead it. */
    private fun restorePose() { last.pose?.takeIf { last.carId == car.id && last.turn == turn.degrees }?.let(engine::restorePose) }

    /** Sensor thread: the phone sits in its holder in another direction than before. */
    private fun turned() {
        recalibrate()
        restorePose()
    }

    /** Never both: whatever ends comes first. */
    private suspend fun useModes(eye: Boolean, rough: Boolean) {
        if (!rough) offRoad.use(false, "", settings.savePlaces)
        useCameraOnly(eye)
        if (rough) offRoad.use(true, ground, settings.savePlaces)
    }

    private fun feedOffRoad(on: Boolean) {
        sensors.raw(if (on) offRoad else null)
        camera.offRoad(on)
    }

    private fun recordingInfo() = RecordingInfo(appVersion(), "${Build.MANUFACTURER} ${Build.MODEL}", turn.degrees)

    private fun useCameraOnly(on: Boolean) {
        // Without the network it stays as it is; to show the sensors' speed as that of the camera would be a lie.
        val done = if (on) road.isNotEmpty() && engine.cameraOnly(road, 1) else engine.cameraOnly("", 1)
        cameraOnly = on && done
        eyeFailed = on && !done
        if (eyeFailed) Log.e("miles", "camera only: no road network")
    }

    private fun gpsSpeed(now: Double): Float? = lastFix?.takeIf { now - it.nanos * 1e-9 in -1.0..FRESH_S && it.speed.isFinite() }?.speed

    private suspend fun beginTrip() {
        val file = if (settings.recordTrips && stores.tripFiles.roomToStart) stores.tripFiles.create(wallStart) else null
        storageFull = settings.recordTrips && file == null
        try { recorder.begin(file?.name) } catch (e: SQLiteException) {
            Log.e("miles", "new trip: ${e.message}")
            storageFull = true
            return
        }
        if (file != null && !engine.startTrip(file.path, tripInfo())) recorder.lostFile()
    }

    /** Stored in the recording. Plain ASCII: the native side passes text on byte by byte. */
    private fun tripInfo() = buildJsonObject {
        put("start", Instant.ofEpochMilli(wallStart).toString())
        put("zone", ZoneId.systemDefault().id)
        put("app", appVersion())
        put("energy", car.energy.name)
        put("cameraOnly", settings.cameraOnly)
        if (settings.offRoad) put("offRoad", true)
        put("widthM", car.widthM)
        put("lensToBumperM", car.lensToBumperM)
    }.toString()

    private fun appVersion() = context.packageManager.getPackageInfo(context.packageName, 0).versionName ?: ""

    private suspend fun loadModels() = withContext(Dispatchers.IO) {
        val models = parts.models()
        road = models.find("road").orEmpty()
        ground = models.find("ground").orEmpty()
        if (settings.cameraOnly) useCameraOnly(true)
        val first = DetectorChoice.next(models.detectors.size, last.detector, last.latencyMs, last.tier, models.detectors.map { ModelPaths.time(it, parts.measured) })
        // If the chosen detector does not load, a smaller one may; and it must not suffer from a broken sign model.
        for (signs in listOf(models.signs, "").distinct()) for (i in first downTo 0) {
            val path = models.detectors.getOrNull(i) ?: continue
            if (!engine.start(models.nets(path, signs, parts.measured), ChipHost.threads)) continue
            detector = i
            modelFailed = signs.isEmpty()
            return@withContext
        }
        // Speed, trip and 3D view of the own car work without any of them.
        engine.start(DriveNets(signs = models.signs), ChipHost.threads)
        modelFailed = true
        Log.e("miles", "no detector (${models.detectors.size} models found)")
    }

    /** Vision thread. Warnings first, everything else afterwards. */
    private fun analyse(frame: Frame) {
        engine.picture(frame)
        engine.reading(parts.seconds())?.let { alerts.offer(it.alertFor(settings), settings, it.time); passOn(it) }
        carefully { taps.forEach { it.offer(frame) }; offRoad.picture(frame) }
    }

    private fun passOn(r: Reading) { if (r.alert.level == AlertLevel.CRITICAL) onCritical(r) }

    /** A mistake in counting kilometres or in the camera view must not end the warnings. */
    private inline fun carefully(work: () -> Unit) {
        try { work() } catch (e: RuntimeException) {
            if (!stumbled) Log.e("miles", "the drive goes on after", e)
            stumbled = true
        }
    }

    /** One step of the drive, 20 times per second, twice while it waits. */
    internal fun tick() {
        val now = parts.seconds()
        val r = engine.reading(now)
        // Again here for warnings that do not come from a picture, such as speeding.
        if (r != null) { alerts.offer(r.alertFor(settings), settings, now); passOn(r) }
        offRoad.tick()
        if (count % 20 == 0L) second(now, r)
        if (count % 2 == 0L) {
            // Nobody knows whether the engine runs in a closed road. The trip counts the time afterwards, without any use.
            if (r != null && !waiting) {
                recorder.add(r, parts.millis())
                if (settings.incidentVideo && incident.update(r)) video.save()
            }
            val rough = offRoad.moment(now, r, lastFix, sensors.shaking)
            tilt.update(rough, settings) { alerts.tilt(settings, now) }
            onMoment(Moment(r, recorder.totals, if (waiting) null else recorder.energyNow, problems, heat.plan, restAfterS, waiting, cameraOnly, if (cameraOnly) gpsSpeed(now) else null, rough))
        }
        count += pace
    }

    private fun second(now: Double, r: Reading?) {
        // Ends by itself if this loop ever stops.
        wake.acquire(WAKE_MS)
        val analysing = r != null && r.fps > 0f && cameraOpen
        if (r != null && analysing) latency = latency?.let { it + (r.latencyMs - it) * 0.05f } ?: r.latencyMs
        val warmth = phone.heat(if (r != null && analysing) r.latencyMs else null)
        val plan = heat.update(now, warmth, settings.powerSaving)
        // Off the road there is no street to see, and the networks for the ground need its time.
        engine.tier(plan.tier, if (offRoad.wanted) 0 else plan.street)
        engine.cool(roomForChips(warmth))
        if (analysing && !settings.powerSaving) tiers[plan.tier]++
        camera.tier(plan.tier)
        offRoad.second(now, heat.hot)

        val speed = r?.speed
        // Whether the car stands for good must not depend on a camera that is switched off then.
        val course = parked.update(now, if (cameraOnly) gpsSpeed(now) else speed, sensors.shaking, phone.charging, carGone, turn.gravity, offRoad.wanted)
        // All the time it waited the car stood. Else the trip would guess a way from the speed with which it drives off.
        if (waiting && course != ParkedWatch.Course.WAITING && r != null) recorder.add(r.copy(speed = 0f), parts.millis())
        waiting = course == ParkedWatch.Course.WAITING
        if (course == ParkedWatch.Course.OVER) {
            // In a closed road this is the last sign of the app. Who left the car needs none.
            if (!parked.leftCar) alerts.hint(settings, now)
            onParked(parked.leftCar)
        } else if (parked.lastMoved == now) recorder.moved()
        val watching = plan.camera && course == ParkedWatch.Course.DRIVING
        // Compressing video also makes heat: it is the first thing to go.
        video.enabled = settings.incidentVideo && watching && (plan.tier > 0 || settings.powerSaving)
        // The service began on the screen, so it may open the camera again although the display is off or another app in front.
        steerCamera(watching)

        remindOfRest(now, speed)
        if (count % (20 * STORAGE_S) == 0L) checkStorage()
        problems = problems(plan)
        if (count > 0 && count % (20 * SAVE_S) == 0L && !waiting) saveSoon(r)
    }

    private fun remindOfRest(now: Double, speed: Float?) {
        val hour = Instant.ofEpochMilli(parts.millis()).atZone(ZoneId.systemDefault()).hour
        val due = breaks.update(now - (lastSecond ?: now), speed?.let { it > 1f }, hour)
        lastSecond = now
        if (due && settings.remindBreak) {
            restAfterS = breaks.atWheelS
            restUntil = now + REST_SHOWN_S
            alerts.hint(settings, now)
        } else if (now > restUntil) restAfterS = null
    }

    private fun steerCamera(allowed: Boolean) {
        val want = allowed && permissions.granted(Permission.CAMERA)
        scope.launch(Dispatchers.Main) {
            if (!started) return@launch
            if (want && !cameraOpen) { cameraOpen = true; camera.open() }
            if (!want && cameraOpen) { cameraOpen = false; camera.close(); picture.clear() }
            if (cameraOpen) camera.second()
        }
    }

    private fun checkStorage() {
        if (!settings.recordTrips || storageFull || stores.tripFiles.roomToGoOn) return
        storageFull = true
        engine.stopTrip()
    }

    private fun problems(plan: HeatPlan): Set<Problem> = buildSet {
        addAll(standingProblems(permissions, gps.switchedOn, stores.notifications.allowed))
        if (!sensors.hasGyroscope) add(Problem.NO_GYROSCOPE)
        if (cameraOnly) removeAll(SENSORS)
        if (modelFailed || eyeFailed) add(Problem.MODEL_FAILED)
        if (storageFull) add(Problem.STORAGE_FULL)
        if (parts.networksMissing()) add(Problem.NETWORKS_MISSING)
        if (!plan.camera) add(Problem.TOO_HOT)
        if (cameraOpen) camera.problem?.let(::add)
        if (settings.sound && alerts.muted) add(Problem.SOUND_OFF)
    }

    private fun saveSoon(r: Reading?) {
        if (!saving.compareAndSet(false, true)) return
        scope.launch(Dispatchers.IO) {
            try {
                recorder.save()
                if (r?.calibrated == true) rememberDrive()
            } catch (e: SQLiteException) {
                Log.e("miles", "autosave: ${e.message}")
                storageFull = true
            } finally { saving.set(false) }
        }
    }

    private suspend fun rememberDrive() {
        // What the camera found out alone is less exact: the next normal drive goes on with the last measured position.
        val pose = if (cameraOnly) last.pose?.takeIf { last.carId == car.id && last.turn == turn.degrees } else engine.pose()?.takeIf { it.size == 6 && it[5] > 0.5f }
        val tier = if (tiers.any { it > 0 }) tiers.indices.maxBy { tiers[it] } else 1
        stores.memory.write(LastDrive(pose, car.id, turn.degrees, detector, latency, tier))
    }

    fun recalibrate() {
        engine.recalibrate()
        offRoad.turned()
    }

    /** A permission was granted during the drive. */
    fun permissionsChanged() { if (started) gps.start() }

    fun saveIncident() { if (settings.incidentVideo) video.save() }

    /** Ends everything and saves the trip. `parked` = nobody pressed the button. Returns the trip's id. */
    suspend fun close(parked: Boolean): Long? {
        jobs.forEach { it.cancelAndJoin() }
        withContext(Dispatchers.Main) {
            started = false
            if (cameraOpen) { cameraOpen = false; camera.close() }
            picture.clear()
        }
        sensors.stop()
        gps.stop()
        phone.stop()
        video.close()
        // The hint that the drive ends is still playing.
        if (parked) delay(ToneMaker.millis(Tone.NOTE).toLong())
        alerts.close()
        return withContext(Dispatchers.IO) {
            engine.stopTrip()
            rememberDrive()
            offRoad.close(settings.savePlaces)
            // Waits for a picture that is still being analysed.
            engine.close()
            // Whoever ends a waiting drive arrived where the car stopped.
            try { recorder.finish(parked || waiting) } catch (e: SQLiteException) {
                // The state of the last autosave is recovered at the next start.
                Log.e("miles", "save: ${e.message}")
                null
            }
        }
    }

    /** After the last step, when the processor may sleep again. */
    fun release() { if (wake.isHeld) wake.release() }

    companion object {
        private const val TICK_MS = 50L
        /** Steps made in one while waiting; a second phone still gets something fresh within a second. */
        private const val WAITING_PACE = 10L
        private const val SAVE_S = 5
        /** Long enough to notice it between two looks at the road. */
        private const val REST_SHOWN_S = 30.0
        private const val STORAGE_S = 10
        private const val FRESH_S = 3.0
        /** Nobody misses these while the camera works alone. */
        private val SENSORS = setOf(Problem.NO_LOCATION_PERMISSION, Problem.LOCATION_OFF, Problem.NO_GYROSCOPE)
        private const val WAKE_MS = 60_000L

        private fun displayTurn(context: Context) =
            (context.getSystemService(DisplayManager::class.java).getDisplay(Display.DEFAULT_DISPLAY)?.rotation ?: 0) * 90

        /** Problems that exist independently of a drive. */
        fun standingProblems(permissions: Permissions, locationOn: Boolean, notificationsOn: Boolean): Set<Problem> = buildSet {
            if (!permissions.granted(Permission.CAMERA)) add(Problem.NO_CAMERA_PERMISSION)
            if (!permissions.granted(Permission.LOCATION)) add(Problem.NO_LOCATION_PERMISSION)
            else if (!locationOn) add(Problem.LOCATION_OFF)
            if (!notificationsOn) add(Problem.NOTIFICATIONS_OFF)
        }
    }
}
