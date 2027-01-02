package com.adasmiles.ui.sample

import android.database.sqlite.SQLiteFullException
import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Canvas
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.Paint
import androidx.compose.ui.graphics.Path
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentRepository
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.CarRepository
import com.adasmiles.contracts.ChipTest
import com.adasmiles.contracts.DriveController
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.ExportFormat
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.LogbookTrip
import com.adasmiles.contracts.Navigation
import com.adasmiles.contracts.NetworkAtWork
import com.adasmiles.contracts.PhoneChips
import com.adasmiles.contracts.ProAccess
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProPrice
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.PurchaseResult
import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.SecondPhone
import com.adasmiles.contracts.Sending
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
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update

/** A phone that can be full: then every part that stores in the database fails as the real one does. */
class FakeDisk {
    var full = false
    fun write() { if (full) throw SQLiteFullException("database or disk is full (code 13 SQLITE_FULL)") }
}

/** Everything the screens need, working in memory. Each part remembers what was asked of it. */
class FakeApp(
    state: DriveState = DriveState(), settings: Settings = Samples.settings, pro: ProStatus = ProStatus(ProKind.TRIAL, 11),
    trips: List<TripRecord> = Samples.trips, cars: List<CarProfile> = listOf(Samples.golf), grants: Map<AppPermission, Grant> = AppPermission.entries.associateWith { Grant.GRANTED },
    val views: ViewSlots = FakeViews(), clips: List<IncidentClip> = emptyList(), phones: List<PairedDevice> = emptyList(),
    accidents: List<AccidentReport> = emptyList(), /** Null: this phone cannot do it. */ val offRoad: FakeOffRoad? = FakeOffRoad(),
) {
    val disk = FakeDisk()
    val drive = FakeDrive(state)
    val trips = FakeTrips(trips, disk)
    val cars = FakeCars(cars, disk)
    val settings = FakeSettings(settings)
    val pro = FakePro(pro)
    val navigation = FakeNavigation()
    val system = FakeSystem(grants, phones)
    val link = FakeSecondPhone()
    val incidents = FakeIncidents(clips, disk)
    val accidents = FakeAccidents(accidents, this.cars)
    val chips = FakeChips()
    /** The wall clock. */
    var now = Samples.NOW
    val deps = UiDeps(drive, this.trips, this.cars, this.settings, this.pro, navigation, views, system, this.accidents, incidents, version = "1.0", now = { now }, secondPhone = link, chips = chips, offRoad = offRoad)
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

class FakeTrips(start: List<TripRecord>, private val disk: FakeDisk = FakeDisk()) : TripRepository {
    override val trips = MutableStateFlow(start)
    /** Their lines stay in the logbook. */
    private val gone = MutableStateFlow(emptyList<TripRecord>())
    override val logbook: Flow<List<LogbookTrip>> = combine(trips, gone) { now, then ->
        (now + then).filter { !it.demo }.map { t -> LogbookTrip(t, listOf(Samples.golf, Samples.zoe).find { it.id == t.carId } ?: CarProfile(t.carId)) }
    }
    val calls = mutableListOf<String>()
    override fun trip(id: Long): Flow<TripRecord?> = trips.map { l -> l.find { it.id == id } }
    override suspend fun points(id: Long): List<TripPoint> = Samples.points
    override suspend fun edit(id: Long, purpose: TripPurpose, business: BusinessDetails, note: String) {
        disk.write()
        calls += "edit"
        trips.update { l -> l.map { if (it.id == id) it.copy(purpose = purpose, business = business, note = note) else it } }
    }
    override suspend fun delete(id: Long) { disk.write(); calls += "delete"; gone.update { l -> l + trips.value.filter { it.id == id } }; trips.update { l -> l.filter { it.id != id } } }
    override suspend fun deleteAll() { disk.write(); calls += "deleteAll"; trips.value = emptyList(); gone.value = emptyList() }
    override suspend fun exportLogbook(carId: Long, fromMillis: Long, toMillis: Long, format: ExportFormat): String? { calls += "export $format of $carId"; return "content://logbook" }
    override suspend fun shareReplay(id: Long, keepPlaces: Boolean): String? { calls += "share places=$keepPlaces"; return "content://replay" }
}

class FakeCars(start: List<CarProfile>, private val disk: FakeDisk = FakeDisk()) : CarRepository {
    override val cars = MutableStateFlow(start)
    override val active = MutableStateFlow(start.firstOrNull() ?: CarProfile())
    override val removed = MutableStateFlow(emptyList<CarProfile>())
    val fills = MutableStateFlow(Samples.fillUps)
    override fun fillUps(carId: Long): Flow<List<FillUp>> = fills.map { l -> l.filter { it.carId == carId } }
    /** The next car finds the last room there is. */
    var fullAfterSaving = false
    override suspend fun save(car: CarProfile): Long {
        disk.write()
        if (fullAfterSaving) { fullAfterSaving = false; disk.full = true }
        val id = if (car.id == 0L) (cars.value.maxOfOrNull { it.id } ?: 0) + 1 else car.id
        val saved = car.copy(id = id)
        cars.update { l -> if (l.any { it.id == id }) l.map { if (it.id == id) saved else it } else l + saved }
        if (active.value.id == id) active.value = saved
        return id
    }
    override suspend fun delete(id: Long) { disk.write(); removed.update { l -> l + cars.value.filter { it.id == id } }; cars.update { l -> l.filter { it.id != id } }; if (active.value.id == id) active.value = cars.value.firstOrNull() ?: CarProfile() }
    override suspend fun choose(id: Long) { disk.write(); cars.value.find { it.id == id }?.let { active.value = it } }
    override suspend fun addFillUp(fillUp: FillUp) { disk.write(); fills.update { it + fillUp.copy(id = (it.maxOfOrNull(FillUp::id) ?: 0) + 1) } }
    override suspend fun deleteFillUp(id: Long) { disk.write(); fills.update { l -> l.filter { it.id != id } } }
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

class FakeSystem(start: Map<AppPermission, Grant>, private val phones: List<PairedDevice> = emptyList()) : SystemSlots {
    override val grants = MutableStateFlow(start)
    val calls = mutableListOf<String>()
    var light: Float? = null
    var screenOn = false
    override fun request(permission: AppPermission) { calls += "request $permission" }
    override fun open(page: SystemPage) { calls += "open $page" }
    override fun enterPictureInPicture(): Boolean { calls += "pip"; return true }
    /** False: a tablet without a phone app. */
    var phone = true
    override fun dial(number: String): Boolean { calls += "dial $number"; return phone }
    override fun share(address: String, mime: String) { calls += "share $address $mime" }
    override fun shareText(fileName: String, mime: String, text: String) { calls += "shareText $fileName" }
    override fun setBrightness(value: Float?) { light = value }
    override fun keepScreenOn(on: Boolean) { screenOn = on }
    override suspend fun pairedDevices() = listOf(PairedDevice("VW BT 4021", "00:11:22:33:44:55"), PairedDevice("Kopfhörer", "00:11:22:33:44:66")) + phones
}

class FakeSecondPhone : SecondPhone {
    override val bluetooth = MutableStateFlow(true)
    override val sending = MutableStateFlow<Sending>(Sending.Off)
    override val receiving = MutableStateFlow<Receiving>(Receiving.Idle)
    val calls = mutableListOf<String>()
    override fun connect(address: String) { calls += "connect $address"; receiving.value = Receiving.Connecting }
    override fun disconnect() { calls += "disconnect"; receiving.value = Receiving.Idle }
}

class FakeAccidents(start: List<AccidentReport>, private val cars: FakeCars) : AccidentRepository {
    val list = MutableStateFlow(start)
    val calls = mutableListOf<String>()
    /** Where the phone is; null if it does not find out. */
    var here: Pair<Double, Double>? = Samples.accident.lat!! to Samples.accident.lon!!
    /** What the camera app has left at the address. */
    var photo = true
    var document: String? = "content://report"
    override val reports: Flow<List<AccidentReport>> = list.map { l -> l.sortedByDescending { it.timeMillis } }
    override val locating = MutableStateFlow(emptySet<Long>())
    override val unsaved = MutableStateFlow(false)
    override fun report(id: Long) = list.map { l -> l.find { it.id == id } }
    /** False: the disk takes its time. */
    val ready = MutableStateFlow(true)
    override suspend fun begin(): Long {
        calls += "begin"
        ready.first { it }
        val id = (list.value.maxOfOrNull { it.id } ?: 0) + 1
        list.update { it + AccidentReport(id, Samples.NOW, Samples.ZONE, ownCar = cars.active.value.name, ownPlate = cars.active.value.plate) }
        locate(id)
        return id
    }
    override fun update(id: Long, change: (AccidentReport) -> AccidentReport) = list.update { l -> l.map { if (it.id == id) change(it) else it } }
    override fun locate(id: Long) { calls += "locate"; here?.let { (lat, lon) -> update(id) { it.copy(lat = lat, lon = lon, place = it.place.ifBlank { Samples.accident.place }) } } }
    override suspend fun delete(id: Long) { calls += "delete"; list.update { l -> l.filter { it.id != id } } }
    override suspend fun newPhoto(id: Long): String? = "content://photo/$id".takeIf { list.value.any { it.id == id } }
    override suspend fun addPhoto(id: Long, taken: Boolean): Boolean {
        calls += "photo $taken"
        if (!taken || !photo) return false
        update(id) { it.copy(photos = it.photos + "${it.photos.size + 1}.jpg") }
        return true
    }
    override suspend fun deletePhoto(id: Long, name: String) = update(id) { it.copy(photos = it.photos - name) }
    override fun photoPath(id: Long, name: String) = "$id/$name"
    override suspend fun export(id: Long): String? { calls += "export"; return document }
}

class FakeIncidents(start: List<IncidentClip>, private val disk: FakeDisk = FakeDisk()) : IncidentShelf {
    override val clips = MutableStateFlow(start)
    override suspend fun keep(id: Long, kept: Boolean) { disk.write(); clips.update { l -> l.map { if (it.id == id) it.copy(kept = kept) else it } } }
    override suspend fun delete(id: Long) { disk.write(); clips.update { l -> l.filter { it.id != id } } }
    override suspend fun deleteAll() { disk.write(); clips.value = emptyList() }
    /** False: no room for the copy. */
    var room = true
    override suspend fun share(id: Long): String? = "content://incident/$id".takeIf { room }
}

/** Stands for the 3D view and the camera with a simple road, or with whatever [draw] shows. */
open class FakeViews(shape: Float? = 4f / 3, private val draw: (@Composable (Scene?, SceneLook, Modifier) -> Unit)? = null) : ViewSlots {
    override val cameraShape = MutableStateFlow(shape)
    @Composable override fun Scene(scene: Scene, look: SceneLook, modifier: Modifier) = draw?.invoke(scene, look, modifier) ?: Road(look.night, modifier)
    @Composable override fun CameraPicture(modifier: Modifier) = draw?.invoke(null, SceneLook(), modifier) ?: Road(false, modifier)
    override suspend fun openReplay(file: String): Replay? = Samples.replay
    /** A road under the sky, a little different for every photo. */
    override suspend fun picture(path: String, side: Int): ImageBitmap? = ImageBitmap(side, side * 3 / 4).also { image ->
        val c = Canvas(image)
        val shift = (path.hashCode().mod(5) - 2) * 0.08f
        val w = image.width.toFloat()
        val h = image.height.toFloat()
        fun fill(color: Long, vararg p: Float) = c.drawPath(Path().apply { moveTo(p[0] * w, p[1] * h); for (i in 2 until p.size step 2) lineTo(p[i] * w, p[i + 1] * h); close() }, Paint().apply { this.color = Color(color) })
        fill(0xFFB8C6D4, 0f, 0f, 1f, 0f, 1f, 0.45f, 0f, 0.45f)
        fill(0xFF6E7A5C, 0f, 0.45f, 1f, 0.45f, 1f, 1f, 0f, 1f)
        fill(0xFF55595F, 0.48f + shift, 0.45f, 0.54f + shift, 0.45f, 1f, 1f, 0.05f, 1f)
        fill(0xFF9C1218, 0.3f - shift, 0.5f, 0.62f - shift, 0.5f, 0.66f - shift, 0.8f, 0.26f - shift, 0.8f)
        fill(0xFF20262E, 0.34f - shift, 0.54f, 0.58f - shift, 0.54f, 0.6f - shift, 0.64f, 0.32f - shift, 0.64f)
    }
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

class FakeChips : PhoneChips {
    override val test = MutableStateFlow<ChipTest>(ChipTest.None)
    val calls = mutableListOf<String>()
    override fun atWork() = listOf(NetworkAtWork("users", "NPU", 4.2f, 38f), NetworkAtWork("scene", "GPU", 21.4f, 5f))
    override fun measure() { calls += "measure"; test.value = ChipTest.Running(0.35f, "scene") }
    override fun stop() { calls += "stop"; test.value = ChipTest.None }
}
