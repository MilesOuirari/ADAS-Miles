package com.adasmiles.ui.drive

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ViewMode
import com.adasmiles.ui.Covered
import com.adasmiles.ui.R
import com.adasmiles.ui.Scene
import com.adasmiles.ui.SceneLook
import com.adasmiles.ui.SystemSlots
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.format
import com.adasmiles.ui.link.SendScreen
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.offroad.OffRoadDrive
import com.adasmiles.ui.offroad.OffRoadNotice
import com.adasmiles.ui.offroad.OffRoadSmallScreen
import com.adasmiles.ui.offroad.RecordingNotice
import com.adasmiles.ui.offroad.rememberOffRoadUi
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** Everything that is shown while a drive or the demo runs. */
@Composable
fun DriveHost(deps: UiDeps, night: Boolean, small: Boolean, destination: String? = null, onDestinationTaken: () -> Unit = {}) {
    val state by deps.drive.state.collectAsStateWithLifecycle()
    val settings by deps.settings.settings.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    val car by deps.cars.active.collectAsStateWithLifecycle()
    val format = format
    val maker = remember { DriveUiMaker() }
    // The demo shows a road, and without the other side there is nothing to show.
    val rough = deps.offRoad.takeIf { settings.offRoad && state.phase != DrivePhase.DEMO }
    val ui = remember(state, settings, pro, car, format, rough) { maker.make(state, settings, pro, car, format, offRoad = rough != null) }

    DisposableEffect(Unit) {
        deps.system.keepScreenOn(true)
        onDispose { deps.system.keepScreenOn(false) }
    }

    val shape by deps.views.cameraShape.collectAsStateWithLifecycle()
    val picture: @Composable (Covered, Modifier) -> Unit = { covered, modifier ->
        if (settings.view == ViewMode.CAMERA && !small && !ui.demo) CameraScreen(state.reading, shape, { deps.views.CameraPicture(it) }, covered, modifier)
        else deps.views.Scene(
            Scene.Live,
            SceneLook(if (settings.view == ViewMode.CAMERA) ViewMode.CHASE else settings.view, night, car.paint, simple = small || settings.powerSaving || state.waiting, surroundings = settings.surroundings, covered = covered), modifier,
        )
    }
    val offRoad = if (rough != null) rememberOffRoadUi(state, ui, settings, deps.now) else null
    if (small) { if (offRoad != null) OffRoadSmallScreen(offRoad, ui) else SmallScreen(ui, picture = picture); return }

    val model = milesModel { DriveViewModel(deps) }
    val panel by model.panel.collectAsStateWithLifecycle()
    val refused by model.refused.collectAsStateWithLifecycle()
    LaunchedEffect(destination, state.phase) {
        // Android lets the drive use camera and GPS in the background only if it began while the app was on the screen.
        if (destination != null && state.phase == DrivePhase.DRIVING) { onDestinationTaken(); model.navigateTo(destination) }
    }
    // Pages to read do not stay in front of a moving car.
    LaunchedEffect(ui.standing, panel) { if (!ui.standing && (panel == DrivePanel.OFF_ROAD || panel == DrivePanel.RECORDING)) model.close() }
    // Back does not end a drive by mistake; the button does it on purpose.
    BackHandler { if (panel != DrivePanel.NONE) model.close() }

    Light(deps.system, if (panel == DrivePanel.HEAD_UP) settings.headUpBrightness else null, state.waiting) {
        when (panel) {
            DrivePanel.DESTINATION -> {
                val places by model.destinations.collectAsStateWithLifecycle()
                UnderAlert(ui) { DestinationPanel(places, typing = ui.standing || ui.demo, noMapApp = refused == DriveViewModel.Refusal.NO_MAP_APP, model::navigateTo, model::close) }
            }
            DrivePanel.HEAD_UP_HELP -> {
                val scope = rememberCoroutineScope()
                UnderAlert(ui) { HeadUpHelp(settings.headUpFlipped, { on -> scope.launch { deps.settings.update { it.copy(headUpFlipped = on) } } }, { model.open(DrivePanel.HEAD_UP, ui.standing) }, model::close, if (deps.secondPhone == null) null else ({ model.open(DrivePanel.SECOND_PHONE, ui.standing) })) }
            }
            DrivePanel.SECOND_PHONE -> UnderAlert(ui) { SendScreen(deps, model::close) }
            DrivePanel.HEAD_UP -> HeadUpScreen(ui, settings.headUpFlipped, model::close)
            DrivePanel.OFF_ROAD -> UnderAlert(ui) { OffRoadNotice(model::acceptOffRoad, model::close) }
            DrivePanel.RECORDING -> UnderAlert(ui) { RecordingNotice(model::recordAfterNotice, model::close) }
            DrivePanel.NONE -> {
                val clock by produceState(format.clock(deps.now()), format) {
                    while (true) { value = format.clock(deps.now()); delay(1000) }
                }
                val notice = if (refused == DriveViewModel.Refusal.NOT_WHILE_DRIVING) stringResource(R.string.drive_not_moving) else null
                if (rough != null && offRoad != null) UnderAlert(ui) { OffRoadDrive(offRoad, ui, rough, model, clock, notice) }
                else DriveScreen(
                    ui, if (ui.demo && settings.view == ViewMode.CAMERA) ViewMode.CHASE else settings.view, clock,
                    DriveActions(
                        end = model::end, nextView = model::nextView, destination = { model.open(DrivePanel.DESTINATION, ui.standing) },
                        headUp = if (pro.has(ProFeature.HEAD_UP)) ({ model.open(DrivePanel.HEAD_UP_HELP, ui.standing) }) else null,
                        incident = if (settings.incidentVideo && !ui.demo) model::saveIncident else null,
                        // Where the road ends one stops anyway, to lock the differential or to look. The camera view has its own tools in that place.
                        offRoad = if (deps.offRoad != null && ui.standing && !ui.demo && settings.view != ViewMode.CAMERA) ({ if (settings.offRoadNoticeSeen) model.switchOffRoad(true) else model.open(DrivePanel.OFF_ROAD, ui.standing) }) else null,
                    ),
                    notice = notice,
                    onNoticeSeen = model::refusalSeen,
                    extra = if (settings.view == ViewMode.CAMERA && !ui.demo) ({ s -> CameraTools(state.reading, settings.showDiagnostics, model::recalibrate, s, deps.chips, settings.cameraOnly, model::switchCameraOnly) }) else null,
                    picture = picture,
                )
            }
        }
    }
}

/**
 * Sets the brightness of the display to [wanted]; null = as the phone decides. While the drive waits, the display would need
 * more than everything else that stays on: it is dimmed until somebody touches it.
 */
@Composable
private fun Light(system: SystemSlots, wanted: Float?, waiting: Boolean, content: @Composable () -> Unit) {
    var touches by remember { mutableIntStateOf(0) }
    val dim by produceState(false, waiting, touches) { value = false; if (waiting) { delay(BRIGHT_MS); value = true } }
    val light = if (dim) DIM else wanted
    DisposableEffect(light) {
        system.setBrightness(light)
        onDispose { system.setBrightness(null) }
    }
    Box(Modifier.pointerInput(Unit) { awaitEachGesture { awaitFirstDown(requireUnconsumed = false, PointerEventPass.Initial); touches++ } }, propagateMinConstraints = true) { content() }
}

/** Not brighter than most phones are at night. */
private const val DIM = 0.05f
private const val BRIGHT_MS = 30_000L

/** A page over the road picture never hides a critical warning. */
@Composable
private fun UnderAlert(ui: DriveUi, page: @Composable () -> Unit) = BoxWithConstraints {
    page()
    (ui.message as? Message.Critical)?.let { AlarmLight(); CriticalAlert(it.kind, DriveScale.of(maxWidth, maxHeight)) }
}
