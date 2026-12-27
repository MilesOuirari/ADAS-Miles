package com.adasmiles.ui.sample

import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.CarRepository
import com.adasmiles.contracts.DriveController
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.ExportFormat
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.Navigation
import com.adasmiles.contracts.ProAccess
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProPrice
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.PurchaseResult
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.SettingsRepository
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripRepository
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.IncidentClip
import com.adasmiles.ui.IncidentShelf
import com.adasmiles.ui.PairedDevice
import com.adasmiles.ui.Replay
import com.adasmiles.ui.Scene
import com.adasmiles.ui.SceneLook
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.SystemSlots
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.ViewSlots
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update

/** Everything the screens need, working in memory. Each part remembers what was asked of it. */
class FakeApp(
    state: DriveState = DriveState(), settings: Settings = Samples.settings, pro: ProStatus = ProStatus(ProKind.TRIAL, 11),
    trips: List<TripRecord> = Samples.trips, cars: List<CarProfile> = listOf(Samples.golf), grants: Map<AppPermission, Grant> = AppPermission.entries.associateWith { Grant.GRANTED },
    val views: ViewSlots = FakeViews(), clips: List<IncidentClip> = emptyList(),
) {
    val drive = FakeDrive(state)
    val trips = FakeTrips(trips)
    val cars = FakeCars(cars)
    val settings = FakeSettings(settings)
    val pro = FakePro(pro)
    val navigation = FakeNavigation()
    val system = FakeSystem(grants)
    val incidents = FakeIncidents(clips)
    val deps = UiDeps(drive, this.trips, this.cars, this.settings, this.pro, navigation, views, system, incidents, version = "1.0", now = { Samples.NOW })
}

class FakeDrive(start: DriveState) : DriveController {
    override val state = MutableStateFlow(start)
    val calls = mutableListOf<String>()
    override fun start() { calls += "start"; state.value = Samples.driving }
    override fun startDemo() { calls += "demo"; state.value = Samples.driving.copy(phase = DrivePhase.DEMO, reading = Samples.following.copy(demo = true)) }
    override fun stop() { calls += "stop"; state.value = DriveState(finishedTrip = Samples.commute.id) }
    override fun recalibrate() { calls += "recalibrate" }
    override fun saveIncident() { calls += "incident" }
    override fun finishedTripSeen() { calls += "seen"; state.update { it.copy(finishedTrip = null) } }
}

class FakeTrips(start: List<TripRecord>) : TripRepository {
    override val trips = MutableStateFlow(start)
    val calls = mutableListOf<String>()
    override fun trip(id: Long): Flow<TripRecord?> = trips.map { l -> l.find { it.id == id } }
    override suspend fun points(id: Long): List<TripPoint> = Samples.points
    override suspend fun edit(id: Long, purpose: TripPurpose, business: BusinessDetails, note: String) {
        calls += "edit"
        trips.update { l -> l.map { if (it.id == id) it.copy(purpose = purpose, business = business, note = note) else it } }
    }
    override suspend fun delete(id: Long) { calls += "delete"; trips.update { l -> l.filter { it.id != id } } }
    override suspend fun deleteAll() { calls += "deleteAll"; trips.value = emptyList() }
    override suspend fun exportLogbook(carId: Long, fromMillis: Long, toMillis: Long, format: ExportFormat): String? { calls += "export $format"; return "content://logbook" }
    override suspend fun shareReplay(id: Long, keepPlaces: Boolean): String? { calls += "share places=$keepPlaces"; return "content://replay" }
}

class FakeCars(start: List<CarProfile>) : CarRepository {
    override val cars = MutableStateFlow(start)
    override val active = MutableStateFlow(start.firstOrNull() ?: CarProfile())
    val fills = MutableStateFlow(Samples.fillUps)
    override fun fillUps(carId: Long): Flow<List<FillUp>> = fills.map { l -> l.filter { it.carId == carId } }
    override suspend fun save(car: CarProfile): Long {
        val id = if (car.id == 0L) (cars.value.maxOfOrNull { it.id } ?: 0) + 1 else car.id
        val saved = car.copy(id = id)
        cars.update { l -> if (l.any { it.id == id }) l.map { if (it.id == id) saved else it } else l + saved }
        if (active.value.id == id) active.value = saved
        return id
    }
    override suspend fun delete(id: Long) { cars.update { l -> l.filter { it.id != id } }; if (active.value.id == id) active.value = cars.value.firstOrNull() ?: CarProfile() }
    override suspend fun choose(id: Long) { cars.value.find { it.id == id }?.let { active.value = it } }
    override suspend fun addFillUp(fillUp: FillUp) { fills.update { it + fillUp.copy(id = (it.maxOfOrNull(FillUp::id) ?: 0) + 1) } }
    override suspend fun deleteFillUp(id: Long) { fills.update { l -> l.filter { it.id != id } } }
}

class FakeSettings(start: Settings) : SettingsRepository {
    override val settings = MutableStateFlow(start)
    override suspend fun update(change: (Settings) -> Settings) = settings.update(change)
}

class FakePro(start: ProStatus) : ProAccess {
    override val status = MutableStateFlow(start)
    /** Invented amounts: the real ones only ever come from the store. */
    override val prices = MutableStateFlow(listOf(ProPrice(ProOffer.MONTHLY, "1,11 €"), ProPrice(ProOffer.YEARLY, "11,11 €"), ProPrice(ProOffer.HOLIDAY_PASS, "2,22 €")))
    var answer = PurchaseResult.DONE
    val bought = mutableListOf<ProOffer>()
    override suspend fun buy(activity: Any, offer: ProOffer): PurchaseResult {
        bought += offer
        if (answer == PurchaseResult.DONE) status.value = ProStatus(ProKind.SUBSCRIBED)
        return answer
    }
    override suspend fun restore() = status.value.kind == ProKind.SUBSCRIBED
}

class FakeNavigation(var installed: Boolean = true) : Navigation {
    val asked = mutableListOf<String>()
    override fun navigateTo(destination: String): Boolean { asked += destination; return installed }
}

class FakeSystem(start: Map<AppPermission, Grant>) : SystemSlots {
    override val grants = MutableStateFlow(start)
    val calls = mutableListOf<String>()
    var light: Float? = null
    var screenOn = false
    override fun request(permission: AppPermission) { calls += "request $permission" }
    override fun open(page: SystemPage) { calls += "open $page" }
    override fun enterPictureInPicture(): Boolean { calls += "pip"; return true }
    override fun share(address: String, mime: String) { calls += "share $address $mime" }
    override fun shareText(fileName: String, mime: String, text: String) { calls += "shareText $fileName" }
    override fun setBrightness(value: Float?) { light = value }
    override fun keepScreenOn(on: Boolean) { screenOn = on }
    override suspend fun pairedDevices() = listOf(PairedDevice("VW BT 4021", "00:11:22:33:44:55"), PairedDevice("Kopfhörer", "00:11:22:33:44:66"))
}

class FakeIncidents(start: List<IncidentClip>) : IncidentShelf {
    override val clips = MutableStateFlow(start)
    override suspend fun keep(id: Long, kept: Boolean) = clips.update { l -> l.map { if (it.id == id) it.copy(kept = kept) else it } }
    override suspend fun delete(id: Long) = clips.update { l -> l.filter { it.id != id } }
    override suspend fun deleteAll() { clips.value = emptyList() }
    override suspend fun share(id: Long): String? = "content://incident/$id"
}

/** Stands for the 3D view and the camera with a simple road, or with whatever [draw] shows. */
open class FakeViews(shape: Float? = 4f / 3, private val draw: (@Composable (Scene?, SceneLook, Modifier) -> Unit)? = null) : ViewSlots {
    override val cameraShape = MutableStateFlow(shape)
    @Composable override fun Scene(scene: Scene, look: SceneLook, modifier: Modifier) = draw?.invoke(scene, look, modifier) ?: Road(look.night, modifier)
    @Composable override fun CameraPicture(modifier: Modifier) = draw?.invoke(null, SceneLook(), modifier) ?: Road(false, modifier)
    override suspend fun openReplay(file: String): Replay? = Samples.replay
}

@Composable
private fun Road(night: Boolean, modifier: Modifier) = Canvas(modifier) {
    val h = size.height * 0.5f
    drawRect(Brush.verticalGradient(if (night) listOf(Color(0xFF06080C), Color(0xFF1C2532)) else listOf(Color(0xFFC9D3DE), Color(0xFFEEF2F6)), 0f, h))
    drawRect(if (night) Color(0xFF12171F) else Color(0xFFD6DCE3), Offset(0f, h))
    val mid = size.width / 2
    drawPath(Path().apply { moveTo(mid - 6, h); lineTo(mid + 6, h); lineTo(size.width * 0.95f, size.height); lineTo(size.width * 0.05f, size.height); close() }, if (night) Color(0xFF1B222C) else Color(0xFFB9C2CC))
    for (side in intArrayOf(-1, 1)) drawLine(Color.White, Offset(mid + side * 6, h), Offset(mid + side * size.width * 0.38f, size.height), 6f)
}
