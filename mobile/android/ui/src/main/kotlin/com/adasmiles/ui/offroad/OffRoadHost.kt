package com.adasmiles.ui.offroad

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.OffRoadControl
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.Settings
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Point
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.digitBox
import com.adasmiles.ui.drive.DriveUi
import com.adasmiles.ui.drive.DriveViewModel
import com.adasmiles.ui.drive.Message
import com.adasmiles.ui.drive.SmallScreen
import com.adasmiles.ui.format
import kotlinx.coroutines.delay

/** What the off-road mode shows at this moment. */
@Composable
internal fun rememberOffRoadUi(state: DriveState, drive: DriveUi, settings: Settings, now: () -> Long): OffRoadUi {
    val maker = remember { OffRoadUiMaker() }
    val format = format
    return remember(state, drive, settings, format) { maker.make(state.offRoad, drive, settings, format, now()) }
}

/** The off-road screen with everything that moves it. */
@Composable
internal fun OffRoadDrive(ui: OffRoadUi, drive: DriveUi, control: OffRoadControl, model: DriveViewModel, clock: String, notice: String?) {
    val way by sampled(control, control::way)
    val ground by sampled(control to ui.sees) { if (ui.sees) control.ground() else null }
    var forgetting by remember { mutableStateOf(false) }
    var level by remember { mutableStateOf(false) }
    OffRoadScreen(
        ui, drive.standing, clock, way, ground,
        OffRoadActions(
            end = model::end, goBack = model::goBack, record = { model.record(it, drive.standing) }, leave = { model.switchOffRoad(false) },
            zero = { level = true }, newWay = { forgetting = true },
        ),
        notice, model::refusalSeen,
    )
    // A question never stays in front of a moving car or of a warning.
    val calm = drive.standing && drive.message !is Message.Critical
    LaunchedEffect(calm) { if (!calm) { forgetting = false; level = false } }
    val zero = { level = false; model.zeroTilt() }
    if (level && calm) {
        if (ui.zeroOld) Confirm(
            stringResource(R.string.tilt_zero_old_ask), stringResource(R.string.tilt_zero_old_text), stringResource(R.string.tilt_zero_do), zero, { level = false }, danger = false,
            stringResource(R.string.tilt_zero_fits), { level = false; model.zeroFits() },
        ) else Confirm(stringResource(R.string.tilt_zero_ask), stringResource(R.string.tilt_zero_text), stringResource(R.string.tilt_zero_do), zero, { level = false }, danger = false)
    }
    if (forgetting && calm) Confirm(
        stringResource(R.string.way_new_ask), stringResource(R.string.way_new_text), stringResource(R.string.way_new), { forgetting = false; model.newWay() }, { forgetting = false },
    )
}

/** Asks [read] a few times per second while somebody can see the answer. */
@Composable
private fun <T> sampled(key: Any?, read: () -> T?): State<T?> {
    val life = LocalLifecycleOwner.current
    return produceState(read(), key, life) { life.repeatOnLifecycle(Lifecycle.State.STARTED) { while (true) { value = read(); delay(SAMPLE_MS) } } }
}

private const val SAMPLE_MS = 250L

/** In the small window above a map app: speed, both leans, the sign of a warning, and the red dot of a recording. */
@Composable
internal fun OffRoadSmallScreen(ui: OffRoadUi, drive: DriveUi) = SmallScreen(drive, shade = false) { _, modifier ->
    BoxWithConstraints(modifier) {
        val u = minOf(maxHeight.value / 135, maxWidth.value / 240)
        // Beside the sign of a warning there is only room for the dot.
        val alone = drive.message == null
        if (ui.recorder.on) SmallRecorder(ui.recorder, alone, u, Modifier.align(Alignment.BottomStart).padding(start = ((if (alone) 14 else 64) * u).dp, bottom = (14 * u).dp))
        Column(Modifier.align(Alignment.CenterEnd).fillMaxHeight().fillMaxWidth(0.58f).padding((12 * u).dp), Arrangement.spacedBy((4 * u).dp)) {
            SmallTilt(ui.side, TiltView.BEHIND, u, Modifier.weight(1f))
            SmallTilt(ui.nose, TiltView.SIDE, u, Modifier.weight(1f))
        }
    }
}

/** The same red dot as on the whole screen: who films has to see it, also above the map. */
@Composable
private fun SmallRecorder(r: RecorderUi, time: Boolean, u: Float, modifier: Modifier) {
    val p = Miles.colors
    val hot = r.mode == RecorderMode.PAUSED_HOT
    val spoken = stringResource(R.string.recorder_spoken, if (hot) stringResource(R.string.recorder_hot) else r.time)
    Row(modifier.clearAndSetSemantics { contentDescription = spoken }, Arrangement.spacedBy((5 * u).dp), Alignment.CenterVertically) {
        if (hot) Icon(Icons.heat, null, Modifier.size((20 * u).dp), tint = p.cautionInk) else Canvas(Modifier.size((13 * u).dp)) { drawCircle(p.alarmGlow) }
        if (time && !hot) Text(r.time, style = Type.driveValue((17 * u).sp), color = p.ink, maxLines = 1, softWrap = false)
    }
}

@Composable
private fun SmallTilt(t: TiltUi, view: TiltView, u: Float, modifier: Modifier) {
    val p = Miles.colors
    val spoken = spoken(t, view)
    Row(
        modifier.fillMaxWidth().then(if (t.over) Modifier.background(p.caution, RoundedCornerShape((10 * u).dp)) else Modifier).padding((3 * u).dp).clearAndSetSemantics { contentDescription = spoken },
        Arrangement.spacedBy((4 * u).dp), Alignment.CenterVertically,
    ) {
        TiltPicture(t, view, Modifier.weight(1f).fillMaxHeight())
        val size = (26 * u).sp
        Text(t.degrees?.let { format.degrees(it.toDouble()) } ?: UNKNOWN, Modifier.width((54 * u).dp).digitBox(size), style = Type.digits(size), color = if (t.over) p.onCaution else if (t.degrees == null) p.faint else p.ink, maxLines = 1, softWrap = false)
    }
}

/** What the mode can do and, above all, what it cannot. Shown when it is switched on for the first time. */
@Composable
fun OffRoadNotice(onAccept: () -> Unit, onBack: () -> Unit) = Page(
    stringResource(R.string.offroad), onBack, bottom = { Button(stringResource(R.string.offroad_switch_on), onAccept, Modifier.fillMaxWidth(), icon = Icons.mountains) },
) {
    Point(Icons.tilt, R.string.offroad_about_tilt)
    Point(Icons.wayBack, R.string.offroad_about_way)
    Point(Icons.eyeLimited, R.string.offroad_about_ground)
    Point(Icons.road, R.string.offroad_about_warnings)
}

/** Before the first recording of a drive: other people and their property may be in the picture. */
@Composable
fun RecordingNotice(onAccept: () -> Unit, onBack: () -> Unit) = Page(
    stringResource(R.string.recording_title), onBack, bottom = { Button(stringResource(R.string.recording_start), onAccept, Modifier.fillMaxWidth(), icon = Icons.record) },
) {
    Point(Icons.record, R.string.recording_about_what)
    Point(Icons.people, R.string.recording_about_people)
    Point(Icons.phone, R.string.recording_about_stays)
}
