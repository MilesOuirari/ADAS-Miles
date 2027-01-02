package com.adasmiles.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.ImageBitmap
import com.adasmiles.contracts.AccidentRepository
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.CarRepository
import com.adasmiles.contracts.DriveController
import com.adasmiles.contracts.Navigation
import com.adasmiles.contracts.OffRoadControl
import com.adasmiles.contracts.PhoneChips
import com.adasmiles.contracts.ProAccess
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.SecondPhone
import com.adasmiles.contracts.SettingsRepository
import com.adasmiles.contracts.TripRepository
import com.adasmiles.contracts.ViewMode
import com.adasmiles.ui.trips.TripDraft
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.StateFlow

/**
 * Everything the screens need from outside. The app module fills it once and keeps it for the life of the
 * process: view models hold on to it across rotations, so nothing in here may refer to an activity.
 */
class UiDeps(
    val drive: DriveController,
    val trips: TripRepository,
    val cars: CarRepository,
    val settings: SettingsRepository,
    val pro: ProAccess,
    val navigation: Navigation,
    val views: ViewSlots,
    val system: SystemSlots,
    val accidents: AccidentRepository,
    /** Videos of incidents; null hides everything about them. */
    val incidents: IncidentShelf? = null,
    /** Shown on the page about the app. */
    val version: String = "",
    /** Name, address and e-mail of whoever offers the app, as the law asks for; empty hides the section. */
    val provider: String = "",
    /** Wall clock in milliseconds. */
    val now: () -> Long = System::currentTimeMillis,
    /** Link to a second phone; null hides everything about it. */
    val secondPhone: SecondPhone? = null,
    /** Which chips work for the camera; null hides everything about them. */
    val chips: PhoneChips? = null,
    /** Off-road mode; null hides everything about it. */
    val offRoad: OffRoadControl? = null,
) {
    val disk = Disk()
    /** What was typed about trips and found no room when their page was left, by the id of the trip. */
    internal val tripDrafts = mutableMapOf<Long, TripDraft>()
}

/** What the activity knows about its window. The size is measured by the screens themselves. */
@Immutable
data class WindowInfo(
    /** The window is the small picture-in-picture one: only speed, limit, alert and 3D view are drawn. */
    val pictureInPicture: Boolean = false,
)

// Pictures that the screens cannot draw themselves

interface ViewSlots {
    /**
     * The 3D view. It fills [modifier] and draws no text. The element stays the same while [scene] and [look]
     * change, so the implementation should update its surface instead of building a new one.
     */
    @Composable
    fun Scene(scene: Scene, look: SceneLook, modifier: Modifier)

    /**
     * The picture that was analysed last, filling [modifier]. The screens give it the shape of
     * [cameraShape], so boxes from [com.adasmiles.contracts.SeenRoadUser] fit without conversion.
     */
    @Composable
    fun CameraPicture(modifier: Modifier)

    /** Width divided by height of the upright camera picture; null before the first one. */
    val cameraShape: StateFlow<Float?>

    /** Opens the recording at [com.adasmiles.contracts.TripRecord.file]; null if it is missing or damaged. May block. */
    suspend fun openReplay(file: String): Replay?

    /** A photo from the storage, upright and at most [side] pixels long; null if it cannot be read. */
    suspend fun picture(path: String, side: Int): ImageBitmap?
}

/** What the 3D view shows. */
sealed interface Scene {
    /** The own car on an empty road. */
    data object Parked : Scene

    /** The drive or demo that is running. */
    data object Live : Scene

    /** A recorded trip. [seconds] is asked for every picture, from any thread. */
    class Recorded(val replay: Replay, val seconds: () -> Double) : Scene
}

@Immutable
data class SceneLook(
    /** [ViewMode.CAMERA] never arrives here. */
    val angle: ViewMode = ViewMode.CHASE,
    val night: Boolean = true,
    /** Number of the own car's colour, see [com.adasmiles.contracts.CarProfile.paint]. */
    val paint: Int = 0,
    /** Fewer pictures per second and no reflections: small window or power saving. */
    val simple: Boolean = false,
    /** Junctions, traffic lights, houses and trees too. */
    val surroundings: Boolean = true,
    val covered: Covered = Covered.Nothing,
)

/** Part of the view hidden behind other elements, as a share of its size. Car and road stay in the free part. */
@Immutable
data class Covered(val left: Float = 0f, val top: Float = 0f, val right: Float = 0f, val bottom: Float = 0f) {
    companion object { val Nothing = Covered() }
}

/** An opened recording. [reading] may be called from any thread, also while closing. */
interface Replay : AutoCloseable {
    /** Length in seconds. */
    val length: Double
    val moments: List<ReplayMoment>
    /** What the driver was shown at that second; null outside of the recording. */
    fun reading(seconds: Double): Reading?
}

data class ReplayMoment(val seconds: Double, val kind: AlertKind)

// Things only the activity or the system can do

enum class AppPermission { CAMERA, LOCATION, NOTIFICATIONS, BLUETOOTH }

enum class Grant {
    GRANTED,
    /** [SystemSlots.request] shows the question of the system. */
    ASKABLE,
    /** The system does not ask any more; only its settings help. */
    BLOCKED,
}

enum class SystemPage { APP, LOCATION, NOTIFICATIONS, SUBSCRIPTIONS, BLUETOOTH }

interface SystemSlots {
    /**
     * State of all permissions, up to date whenever the app comes to the screen or a question was answered.
     * A permission that this version of Android does not know counts as granted. Location is only granted if it is exact.
     */
    val grants: StateFlow<Map<AppPermission, Grant>>

    /** Shows the question of the system. The answer arrives through [grants]. */
    fun request(permission: AppPermission)

    fun open(page: SystemPage)

    /** Shrinks the app to the small window. False if the phone cannot do it or the driver has switched it off. */
    fun enterPictureInPicture(): Boolean

    /** Opens the phone app with a number; the driver calls himself. False if this device has none. */
    fun dial(number: String): Boolean

    /** Opens the share sheet of the system for a content address made by one of the repositories. */
    fun share(address: String, mime: String)

    /** The same for a text that becomes a file named [fileName]. */
    fun shareText(fileName: String, mime: String, text: String)

    /** Brightness of the window, 0..1; null = as the phone decides. */
    fun setBrightness(value: Float?)

    fun keepScreenOn(on: Boolean)

    /** Paired Bluetooth devices by name; empty without permission or with Bluetooth off. */
    suspend fun pairedDevices(): List<PairedDevice>
}

data class PairedDevice(val name: String, val address: String, val phone: Boolean = false)

/** Videos of incidents that were saved on the phone. */
interface IncidentShelf {
    val clips: Flow<List<IncidentClip>>
    /** Kept clips are not deleted by themselves. */
    suspend fun keep(id: Long, kept: Boolean)
    suspend fun delete(id: Long)
    /** Kept ones too. */
    suspend fun deleteAll()
    /** Content address of a copy that other apps may read, or null on error. */
    suspend fun share(id: Long): String?
}

data class IncidentClip(val id: Long, val timeMillis: Long, val seconds: Double, val kept: Boolean)
