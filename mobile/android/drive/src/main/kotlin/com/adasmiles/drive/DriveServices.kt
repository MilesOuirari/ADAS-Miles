package com.adasmiles.drive

import android.annotation.SuppressLint
import android.app.Activity
import android.app.Application
import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.os.SystemClock
import android.util.Log
import com.adasmiles.contracts.AccidentRepository
import com.adasmiles.contracts.CarRepository
import com.adasmiles.contracts.DriveController
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.Navigation
import com.adasmiles.contracts.OffRoadControl
import com.adasmiles.contracts.PhoneChips
import com.adasmiles.contracts.ProAccess
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.SecondPhone
import com.adasmiles.contracts.SettingsRepository
import com.adasmiles.contracts.TripRepository
import com.adasmiles.drive.accident.AccidentStore
import com.adasmiles.drive.accident.PhonePosition
import com.adasmiles.drive.billing.ProStore
import com.adasmiles.drive.billing.createStore
import com.adasmiles.drive.camera.CameraPicture
import com.adasmiles.drive.car.CarBluetooth
import com.adasmiles.drive.car.CarLinkReceiver
import com.adasmiles.drive.chips.ChipHost
import com.adasmiles.drive.chips.ChipLab
import com.adasmiles.drive.chips.PhoneBench
import com.adasmiles.drive.incident.Incidents
import com.adasmiles.drive.link.BluetoothRadio
import com.adasmiles.drive.link.LinkFormat
import com.adasmiles.drive.link.Message
import com.adasmiles.drive.link.SecondPhoneLink
import com.adasmiles.drive.models.ModelStore
import com.adasmiles.drive.offroad.OffRoadDesk
import com.adasmiles.drive.offroad.Recordings
import com.adasmiles.drive.offroad.SegmentRecorder
import com.adasmiles.drive.offroad.WayFile
import com.adasmiles.drive.offroad.WayTidy
import com.adasmiles.drive.route.MapNavigation
import com.adasmiles.drive.storage.CarStore
import com.adasmiles.drive.storage.MilesDatabase
import com.adasmiles.drive.storage.SettingsStore
import com.adasmiles.drive.storage.SystemPlaces
import com.adasmiles.drive.storage.TripFiles
import com.adasmiles.drive.storage.TripStore
import com.adasmiles.drive.storage.preferences
import com.adasmiles.engine.RecordedTrip
import java.io.File
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/**
 * Everything the screens need, once per app. Get it with [DriveServices.get] in
 * Application.onCreate or Activity.onCreate:
 *
 * - pass every intent of the activity to [startedByCar] and start the drive if it says so,
 * - show [scene] in the 3D view and `CameraPictureView(context, camera)` as camera view,
 * - keep the small window up to date with [com.adasmiles.drive.route.SmallWindow].
 *
 * Permissions and the state of the store are checked again by itself whenever the app
 * comes to the screen.
 */
class DriveServices private constructor(app: Application) {
    // A failed background job must not take the drive down with it.
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default +
        CoroutineExceptionHandler { _, e -> Log.e("miles", "background job", e) })
    private val db = MilesDatabase.open(app)
    private val settingsStore = SettingsStore(preferences(app, "settings", scope))
    private val tripFiles = TripFiles(File(app.noBackupFilesDir, "trips"), "miles")
    private val places = SystemPlaces(app)
    private val way = WayFile(File(app.noBackupFilesDir, "way"))
    private val recordings = Recordings(app)
    private val tripStore = TripStore(app, db, tripFiles, places, replayExport = { from, to, places -> RecordedTrip.export(from, to, places) })
    private val carStore = CarStore(db.cars(), db.trips(), scope, app.getString(R.string.default_car))
    private val proStore = ProStore(preferences(app, "pro", scope), createStore(app), scope)
    private val notifications = Notifications(app)
    private val effective = combine(settingsStore.settings, proStore.status, ::within)
        .stateIn(scope, SharingStarted.Eagerly, within(settingsStore.settings.value, proStore.status.value))

    /** Pictures for the optional camera view. */
    val camera = CameraPicture()
    val incidents = Incidents(app, db.incidents(), TripFiles(File(app.noBackupFilesDir, "incidents"), "mp4"))
    private val modelStore = ModelStore(app)
    private val models = { ChipHost.set(app); modelStore.prepare() }
    internal val control = DriveControl(
        DriveParts(app, recorder = { SegmentRecorder(recordings.folders) }, models = models, networksMissing = { modelStore.lacksRoom }),
        DriveStores(tripStore, tripFiles, incidents, PhoneMemory(preferences(app, "phone", scope)), effective, notifications, way),
        carStore, scope, camera, onCritical = ::warnSecondPhone,
    )
    private val wayTidy = WayTidy(way, { settingsStore.settings.value.savePlaces }, { control.state.value.phase != DrivePhase.IDLE }, control::wasCutOff)
    private val radio = BluetoothRadio(app, Permissions(app))
    private val link: SecondPhoneLink = SecondPhoneLink(
        radio, settingsStore.settings, proStore.status, control.state, scope,
        Message.Hello(LinkFormat.VERSION, app.applicationInfo.loadLabel(app.packageManager).toString(), app.packageManager.getPackageInfo(app.packageName, 0).versionName.orEmpty()),
    ) { SystemClock.elapsedRealtimeNanos() * 1e-9 }

    private val accidentStore = AccidentStore(
        app, File(app.noBackupFilesDir, "accidents"), scope, carStore::chosen, PhonePosition(app) { control.state.value.reading },
        places, { settingsStore.settings.value.savePlaces },
    )

    // Only now it is known whether all networks have found room.
    private val lab = ChipLab(PhoneBench(app) { models().networks.also { control.refresh() } }, scope)

    val controller: DriveController get() = control
    val chips: PhoneChips get() = lab
    val trips: TripRepository get() = tripStore
    val cars: CarRepository get() = carStore
    val accidents: AccidentRepository get() = accidentStore
    val settings: SettingsRepository get() = settingsStore
    val pro: ProAccess get() = proStore
    val offRoad: OffRoadControl = OffRoadDesk(recordings, way) { control.offRoad }.also { tripStore.alsoDelete = it::newWay }
    val navigation: Navigation = MapNavigation(app)
    val permissions = Permissions(app)
    val bluetooth = CarBluetooth(app)
    /** The link between a phone in the holder and one on the dashboard. */
    val secondPhone: SecondPhone get() = link

    /** Live drive or demo for the 3D view; null = nothing is running. */
    val scene: StateFlow<LiveScene?> get() = control.scene

    /** True exactly once if the driver tapped "start the drive" after his car connected. */
    fun startedByCar(intent: Intent?): Boolean = Notifications.takeStart(intent)

    init {
        app.registerActivityLifecycleCallbacks(object : Application.ActivityLifecycleCallbacks {
            private var visible = 0
            override fun onActivityStarted(a: Activity) {
                if (visible++ == 0) { scope.launch { proStore.refresh() }; scope.launch(Dispatchers.IO) { wayTidy.now() }; lab.shown(true) }
            }
            override fun onActivityStopped(a: Activity) {
                visible = (visible - 1).coerceAtLeast(0)
                if (visible == 0 && !a.isChangingConfigurations) { control.hidden(); lab.shown(false) }
            }
            override fun onActivityCreated(a: Activity, b: Bundle?) = Unit
            // Also after the system's question for a permission, which only pauses the app.
            override fun onActivityResumed(a: Activity) { control.refresh(); radio.refresh() }
            override fun onActivityPaused(a: Activity) = Unit
            override fun onActivitySaveInstanceState(a: Activity, b: Bundle) = Unit
            override fun onActivityDestroyed(a: Activity) = Unit
        })
        scope.launch {
            settingsStore.settings.map { it.autoStartDevice.isNotEmpty() }.distinctUntilChanged().collect { CarLinkReceiver.listen(app, it) }
        }
        scope.launch { control.state.map { it.phase != DrivePhase.IDLE }.distinctUntilChanged().collect(lab::driving) }
        scope.launch {
            val s = settingsStore.settings.value
            tripStore.tidy(s.keepReplayDays, s.savePlaces)
            incidents.tidy()
        }
        scope.launch(Dispatchers.IO) { wayTidy.watch(settingsStore.settings.map { it.savePlaces }) }
    }

    private fun warnSecondPhone(r: Reading) { link.critical(r) }

    companion object {
        @SuppressLint("StaticFieldLeak") // Holds only the application.
        @Volatile private var instance: DriveServices? = null

        fun get(context: Context): DriveServices = instance ?: synchronized(this) {
            instance ?: DriveServices(context.applicationContext as Application).also { instance = it }
        }
    }
}
