package com.adasmiles.ui.offroad

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringArrayResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.WayPicture
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Motion
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.digitBox
import com.adasmiles.ui.design.sky
import com.adasmiles.ui.drive.Band
import com.adasmiles.ui.drive.DriveButton
import com.adasmiles.ui.drive.DriveScale
import com.adasmiles.ui.drive.EndButton
import com.adasmiles.ui.drive.Message
import com.adasmiles.ui.drive.MessageBand
import com.adasmiles.ui.drive.TripValue
import com.adasmiles.ui.drive.controlsShown
import com.adasmiles.ui.format
import kotlinx.coroutines.delay

/** What the driver can do in the off-road mode. */
@Immutable
class OffRoadActions(
    val end: () -> Unit = {}, val goBack: (Boolean) -> Unit = {}, val record: (Boolean) -> Unit = {}, /** To the road view. */ val leave: () -> Unit = {},
    val zero: () -> Unit = {}, val newWay: () -> Unit = {},
)

/**
 * The display for rough ground: how far the car leans, the way back, and few numbers. The tilt stands still in its place
 * whatever else comes and goes; the way takes the room that is left. Warnings about traffic lie above, see DriveHost.
 */
@Composable
fun OffRoadScreen(
    ui: OffRoadUi, standing: Boolean, clock: String, way: WayPicture?, ground: GroundPicture?, actions: OffRoadActions, notice: String? = null, onNoticeSeen: () -> Unit = {},
) = CompositionLocalProvider(LocalDensity provides Density(LocalDensity.current.density, 1f)) {
    var touches by remember { mutableIntStateOf(0) }
    val controls = controlsShown(standing, touches)
    LaunchedEffect(notice) { if (notice != null) { delay(NOTICE_MS); onNoticeSeen() } }
    BoxWithConstraints(Modifier.fillMaxSize().sky().pointerInput(Unit) { detectTapGestures { touches++ } }.windowInsetsPadding(WindowInsets.safeDrawing)) {
        val s = DriveScale.of(maxWidth, maxHeight)
        val wide = maxWidth > maxHeight
        // Two instruments beside each other, as high as their pictures need it.
        val dials = minOf((maxWidth - s.dp(42)) / 2 * 0.80f + s.dp(88), maxHeight * 0.29f)
        val pictures = @Composable { m: Modifier ->
            Column(m, Arrangement.spacedBy(s.dp(12))) {
                OffRoadLine(ui, notice, s, slim = wide)
                Surroundings(ui, way, ground, s, Modifier.weight(1f).fillMaxWidth())
            }
        }
        if (wide) Row(Modifier.fillMaxSize().padding(horizontal = s.dp(16), vertical = s.dp(12)), Arrangement.spacedBy(s.dp(14))) {
            Column(Modifier.width(maxOf(s.dp(210), 178.dp)).fillMaxHeight(), Arrangement.SpaceBetween) {
                Column(verticalArrangement = Arrangement.spacedBy(s.dp(20))) { Top(ui, clock, s); BigSpeed(ui.speed, s) }
                Quiet(ui, s, lines = 2)
                Values(ui, s, Modifier.fillMaxWidth())
            }
            Column(Modifier.width(s.dp(202)).fillMaxHeight(), Arrangement.spacedBy(s.dp(8))) {
                TiltDial(ui.side, TiltView.BEHIND, s, Modifier.weight(1f).fillMaxWidth())
                TiltDial(ui.nose, TiltView.SIDE, s, Modifier.weight(1f).fillMaxWidth())
            }
            Column(Modifier.weight(1f).fillMaxHeight(), Arrangement.spacedBy(s.dp(10))) {
                pictures(Modifier.weight(1f))
                if (standing) StandingRow(ui, actions, s)
            }
            // The room of the buttons stays free without them: nothing may jump on a rough track.
            val width = s.dp(96).coerceAtLeast(80.dp)
            Box(Modifier.width(width).fillMaxHeight()) {
                this@Row.AnimatedVisibility(controls, enter = fadeIn(Motion.quick()), exit = fadeOut(Motion.calm())) {
                    Column(Modifier.fillMaxSize(), Arrangement.spacedBy(s.dp(8))) { ButtonSet(ui, actions, s) { Modifier.fillMaxWidth().weight(1f) } }
                }
            }
        } else Column(Modifier.fillMaxSize().padding(horizontal = s.dp(16)).padding(top = s.dp(10), bottom = s.dp(14)), Arrangement.spacedBy(s.dp(12))) {
            Top(ui, clock, s)
            Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween, Alignment.CenterVertically) { BigSpeed(ui.speed, s); Values(ui, s) }
            Row(Modifier.fillMaxWidth().height(dials), Arrangement.spacedBy(s.dp(10))) {
                TiltDial(ui.side, TiltView.BEHIND, s, Modifier.weight(1f).fillMaxHeight())
                TiltDial(ui.nose, TiltView.SIDE, s, Modifier.weight(1f).fillMaxHeight())
            }
            Quiet(ui, s, Modifier.align(Alignment.CenterHorizontally))
            pictures(Modifier.weight(1f))
            AnimatedVisibility(controls, enter = fadeIn(Motion.quick()) + expandVertically(Motion.quick()), exit = fadeOut(Motion.calm()) + shrinkVertically(Motion.calm())) {
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    if (standing) StandingRow(ui, actions, s)
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) { ButtonSet(ui, actions, s) { Modifier.weight(1f).heightIn(min = s.dp(80)) } }
                }
            }
        }
    }
}

@Composable
private fun Top(ui: OffRoadUi, clock: String, s: DriveScale) = Row(Modifier.fillMaxWidth().heightIn(min = s.dp(32)), Arrangement.SpaceBetween, Alignment.CenterVertically) {
    Text(clock, style = Type.driveValue(s.text(24)), color = Miles.colors.ink, maxLines = 1)
    RecorderTag(ui.recorder, s)
}

/** A red dot and the time while a recording runs; otherwise why it does not. */
@Composable
private fun RecorderTag(r: RecorderUi, s: DriveScale) {
    val p = Miles.colors
    val (icon, word) = when (r.mode) {
        RecorderMode.OFF -> return
        RecorderMode.RUNNING -> null to r.time
        RecorderMode.PAUSED_HOT -> Icons.heat to stringResource(R.string.recorder_hot)
        RecorderMode.FULL -> Icons.storage to stringResource(R.string.recorder_full)
        RecorderMode.FAILED -> Icons.warning to stringResource(R.string.recorder_failed)
    }
    val spoken = stringResource(R.string.recorder_spoken, word)
    Row(Modifier.clearAndSetSemantics { contentDescription = spoken }, Arrangement.spacedBy(s.dp(8)), Alignment.CenterVertically) {
        if (icon == null) Canvas(Modifier.size(s.dp(18))) { drawCircle(p.alarmGlow) } else Icon(icon, null, Modifier.size(s.dp(26)), tint = p.cautionInk)
        Text(word, style = Type.driveValue(s.text(24)), color = p.ink, maxLines = 1)
    }
}

@Composable
private fun BigSpeed(speed: Int?, s: DriveScale) = Column(verticalArrangement = Arrangement.spacedBy(s.dp(10))) {
    val p = Miles.colors
    val unit = format.speedUnit
    val spoken = if (speed == null) stringResource(R.string.speed_unknown) else stringResource(R.string.speed_spoken, speed, unit)
    val size = if ((speed ?: 0) < 100) s.digits(112) else s.figure(66)
    Text(speed?.toString() ?: UNKNOWN, Modifier.semantics { contentDescription = spoken }.digitBox(size), style = Type.digits(size), color = if (speed == null) p.faint else p.ink, maxLines = 1, softWrap = false)
    Text(unit, Modifier.clearAndSetSemantics {}, style = Type.drive(s.text(24)), color = p.quiet, maxLines = 1)
}

/** Direction and height, daylight and climb. */
@Composable
private fun Values(ui: OffRoadUi, s: DriveScale, modifier: Modifier = Modifier) {
    val f = format
    val points = stringArrayResource(R.array.compass_points)
    val course = ui.heading
    val light = ui.lightLeft
    Row(modifier, Arrangement.spacedBy(s.dp(18))) {
        Column(verticalArrangement = Arrangement.spacedBy(s.dp(10))) {
            TripValue(course?.let { f.degrees(it.toDouble()) } ?: UNKNOWN, if (course == null) stringResource(R.string.offroad_course) else points[((course + 22) / 45) % 8], s)
            TripValue(ui.sunset ?: UNKNOWN, if (light == null) stringResource(R.string.offroad_sunset) else stringResource(R.string.offroad_light, f.duration(light * 60.0)), s)
        }
        Column(verticalArrangement = Arrangement.spacedBy(s.dp(10))) {
            TripValue(ui.height?.toString() ?: UNKNOWN, stringResource(R.string.offroad_height), s)
            TripValue(ui.climbed?.toString() ?: UNKNOWN, stringResource(R.string.offroad_climbed), s)
        }
    }
}

/**
 * What is true for longer, the most important first and as many as [lines] hold: that no warning can come, whatever else
 * the band says about the way; and that the numbers hold the lean of the phone in its holder as well, until zero is set.
 */
@Composable
private fun Quiet(ui: OffRoadUi, s: DriveScale, modifier: Modifier = Modifier, lines: Int = 1) {
    val zero = if (ui.side.degrees == null && ui.nose.degrees == null) null else if (!ui.zeroed) R.string.tilt_not_zero else if (ui.zeroOld) R.string.tilt_zero_old else null
    if (!ui.silent && zero == null) return
    val p = Miles.colors
    FlowRow(modifier, Arrangement.spacedBy(s.dp(18)), Arrangement.spacedBy(s.dp(6)), maxLines = lines) {
        if (ui.silent) Row(Modifier.semantics(mergeDescendants = true) { liveRegion = LiveRegionMode.Polite }, Arrangement.spacedBy(s.dp(8)), Alignment.CenterVertically) {
            Icon(Icons.warning, null, Modifier.size(s.dp(26)), tint = p.cautionInk)
            Text(stringResource(R.string.offroad_silent), style = Type.drive(s.text(21)), color = p.ink, maxLines = 1, softWrap = false)
        }
        if (zero != null) Text(stringResource(zero), style = Type.drive(s.text(21), strong = false), color = p.quiet, maxLines = 1, softWrap = false)
    }
}

@Composable
private fun OffRoadLine(ui: OffRoadUi, notice: String?, s: DriveScale, slim: Boolean) {
    val line = ui.line
    val m = Modifier.fillMaxWidth()
    when {
        line is Line.Traffic && line.message is Message.Caution -> MessageBand(line.message, s, m, slim)
        notice != null -> Band(Icons.info, notice, null, s, m, slim = slim)
        line is Line.Traffic -> MessageBand(line.message, s, m, slim)
        line is Line.Way -> {
            val aside = line.aside
            val detail = if (aside == null) line.note.detail?.let { stringResource(it) } else stringResource(if (line.right) R.string.way_aside_right else R.string.way_aside_left, aside.toString())
            Band(line.note.icon, stringResource(line.note.title), detail, s, m, worry = line.note != WayNote.BESIDE && line.note != WayNote.EMPTY, slim = slim)
        }
    }
}

/** What needs a standing car: zero of the tilt, and a new beginning of the way. */
@Composable
private fun StandingRow(ui: OffRoadUi, actions: OffRoadActions, s: DriveScale) {
    if (!ui.canZero && !ui.way.recorded) return
    Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
        // A little more room for the longer word: the smallest phones have just enough of it.
        if (ui.canZero) DriveButton(Icons.level, stringResource(R.string.tilt_zero), actions.zero, s, Modifier.weight(0.94f).heightIn(min = s.dp(76)), edge = EDGE)
        if (ui.way.recorded) DriveButton(Icons.flag, stringResource(R.string.way_new), actions.newWay, s, Modifier.weight(1.06f).heightIn(min = s.dp(76)), edge = EDGE)
    }
}

/** In the same order beside and below the pictures. [place]: room of a button. */
@Composable
private fun ButtonSet(ui: OffRoadUi, actions: OffRoadActions, s: DriveScale, place: () -> Modifier) {
    EndButton(actions.end, s, place(), EDGE)
    DriveButton(Icons.wayBack, stringResource(R.string.way_back), { actions.goBack(!ui.way.goingBack) }, s, place(), on = ui.way.goingBack, edge = EDGE)
    DriveButton(Icons.record, stringResource(R.string.recorder), { actions.record(!ui.recorder.on) }, s, place(), on = ui.recorder.on, edge = EDGE)
    DriveButton(Icons.road, stringResource(R.string.offroad_leave), actions.leave, s, place(), edge = EDGE)
}

private const val NOTICE_MS = 4000L
/** Beside the words of the buttons: on the smallest phones four of them just fit beside each other. */
private const val EDGE = 3
