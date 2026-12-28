package com.adasmiles.app

import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.viewinterop.AndroidView
import com.adasmiles.contracts.ViewMode
import com.adasmiles.drive.DriveServices
import com.adasmiles.drive.accident.Photos
import com.adasmiles.drive.camera.CameraPictureView
import com.adasmiles.drive.incident.Incidents
import com.adasmiles.engine.RecordedTrip
import com.adasmiles.engine.ViewLook
import com.adasmiles.ui.IncidentClip
import com.adasmiles.ui.IncidentShelf
import com.adasmiles.ui.Replay
import com.adasmiles.ui.ReplayMoment
import com.adasmiles.ui.Scene
import com.adasmiles.ui.SceneLook
import com.adasmiles.ui.ViewSlots
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.withContext

/** The 3D view and the camera picture for the screens. */
class AppViews(private val services: DriveServices) : ViewSlots {
    private val parked = SceneFeed({ null }, { 0.0 })
    private val live = SceneFeed({ services.scene.value?.source }, { services.scene.value?.seconds() ?: 0.0 })

    @Composable
    override fun Scene(scene: Scene, look: SceneLook, modifier: Modifier) {
        val feed = when (scene) {
            Scene.Parked -> parked
            Scene.Live -> live
            is Scene.Recorded -> remember(scene) { SceneFeed({ (scene.replay as? OpenReplay)?.trip }, scene.seconds) }
        }
        // A parked car hardly moves: it needs neither a hot phone nor an empty battery.
        SceneSurface(feed, look.native(), if (look.simple || scene == Scene.Parked) 30 else 60, modifier)
    }

    @Composable
    override fun CameraPicture(modifier: Modifier) = AndroidView({ CameraPictureView(it, services.camera) }, modifier)

    override val cameraShape get() = services.camera.shape

    override suspend fun openReplay(file: String): Replay? = RecordedTrip.open(file)?.let(::OpenReplay)

    override suspend fun picture(path: String, side: Int) = withContext(Dispatchers.IO) { Photos.read(File(path), side)?.asImageBitmap() }
}

internal fun SceneLook.native() = ViewLook(
    angle = when (angle) { ViewMode.TOP -> 1; ViewMode.DRIVER -> 2; ViewMode.CHASE, ViewMode.CAMERA -> 0 },
    night = night, paint = paint, detail = if (simple) 0 else 1, surroundings = surroundings,
    coverLeft = covered.left, coverTop = covered.top, coverRight = covered.right, coverBottom = covered.bottom,
)

private class OpenReplay(val trip: RecordedTrip) : Replay {
    override val length = trip.duration.toDouble()
    override val moments = trip.moments().map { ReplayMoment(it.seconds.toDouble(), it.kind) }
    override fun reading(seconds: Double) = trip.reading(seconds)
    override fun close() = trip.close()
}

class IncidentVideos(private val incidents: Incidents) : IncidentShelf {
    override val clips = incidents.all.map { list -> list.map { IncidentClip(it.id, it.timeMillis, it.seconds, it.kept) } }
    override suspend fun keep(id: Long, kept: Boolean) = incidents.keep(id, kept)
    override suspend fun delete(id: Long) = incidents.delete(id)
    override suspend fun deleteAll() = incidents.deleteAll()
    override suspend fun share(id: Long) = incidents.share(id)
}
