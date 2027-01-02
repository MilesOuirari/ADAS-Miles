package com.adasmiles.ui.drive

import android.view.accessibility.AccessibilityManager
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.wrapContentWidth
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.BiasAlignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.core.content.getSystemService
import com.adasmiles.contracts.ViewMode
import com.adasmiles.ui.Covered
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Motion
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format
import kotlinx.coroutines.delay

/** What the driver can do on the drive screen. A missing function has no button. */
@Immutable
class DriveActions(
    val end: () -> Unit = {}, val nextView: () -> Unit = {}, val headUp: (() -> Unit)? = null, val destination: () -> Unit = {}, val incident: (() -> Unit)? = null,
)

/**
 * The driving display. Speed and limit stand in the free sky of the picture, the road stays clear below. Buttons and
 * trip values disappear after a while; a touch anywhere brings the buttons back.
 */
@Composable
fun DriveScreen(
    ui: DriveUi, view: ViewMode, clock: String, actions: DriveActions, notice: String? = null, onNoticeSeen: () -> Unit = {},
    /** Belongs to the camera view; stands above the trip values. */
    extra: (@Composable (DriveScale) -> Unit)? = null, picture: @Composable (Covered, Modifier) -> Unit,
) = CompositionLocalProvider(LocalDensity provides Density(LocalDensity.current.density, 1f)) {
    val p = Miles.colors
    var touches by remember { mutableIntStateOf(0) }
    var controls by remember { mutableStateOf(true) }
    val exploring = LocalContext.current.getSystemService<AccessibilityManager>()?.isTouchExplorationEnabled == true
    LaunchedEffect(touches, ui.standing) {
        controls = true
        // In front of a red light there is time to press something; with a screen reader there always has to be.
        if (!ui.standing && !exploring) { delay(CONTROLS_MS); controls = false }
    }
    LaunchedEffect(notice) { if (notice != null) { delay(NOTICE_MS); onNoticeSeen() } }

    BoxWithConstraints(
        Modifier.fillMaxSize().background(p.skyLow).pointerInput(Unit) { detectTapGestures { touches++ } },
    ) {
        val s = DriveScale.of(maxWidth, maxHeight)
        val wide = maxWidth > maxHeight
        var top by remember(wide) { mutableFloatStateOf(0f) }
        var bottom by remember(wide) { mutableFloatStateOf(0f) }
        val height = constraints.maxHeight.toFloat()
        val width = constraints.maxWidth.toFloat()
        val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
        val insets = WindowInsets.safeDrawing
        val start = if (rtl) insets.getRight(LocalDensity.current, LayoutDirection.Rtl) else insets.getLeft(LocalDensity.current, LayoutDirection.Ltr)
        val end = if (rtl) insets.getLeft(LocalDensity.current, LayoutDirection.Rtl) else insets.getRight(LocalDensity.current, LayoutDirection.Ltr)
        val side = with(LocalDensity.current) { (s.dp(COLUMN).toPx() + start) / width }
        val buttons = with(LocalDensity.current) { (s.dp(BUTTONS).toPx() + end) / width }
        val covered = when {
            // Trucks far ahead rise above the horizon and must not touch the numbers.
            !wide -> Covered(top = top + 0.055f, bottom = bottom)
            rtl -> Covered(left = buttons, top = BAND, right = side)
            else -> Covered(left = side, top = BAND, right = buttons)
        }
        picture(covered, Modifier.fillMaxSize())
        // The camera picture stands beside the text, not below it.
        if (view != ViewMode.CAMERA) Shade(wide, top, bottom, side)

        val critical = ui.message as? Message.Critical
        if (critical != null) AlarmLight()
        // In a dangerous moment only the numbers of that moment stay.
        val secondary = Modifier.alpha(if (critical == null) 1f else 0f)
        if (wide) {
            Row(Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.safeDrawing).padding(horizontal = s.dp(18), vertical = s.dp(14))) {
                Column(Modifier.width(s.dp(COLUMN - 18)).fillMaxHeight(), Arrangement.SpaceBetween) {
                    Column(verticalArrangement = Arrangement.spacedBy(s.dp(22))) {
                        Status(ui, clock, s)
                        SpeedAndSign(ui, s, digits = 118, sign = 84)
                        UnitAndGap(ui, s)
                    }
                    AnimatedVisibility(controls, secondary, enter = fadeIn(Motion.quick()), exit = fadeOut(Motion.calm())) { TripValues(ui, s, showDistance = false) }
                }
                Box(Modifier.weight(1f).fillMaxHeight()) {
                    Messages(ui, notice, s, Modifier.align(Alignment.TopCenter).padding(horizontal = s.dp(14)))
                    if (extra != null) Box(Modifier.align(Alignment.BottomCenter).padding(horizontal = s.dp(14))) { extra(s) }
                    if (actions.incident != null) DriveButton(Icons.record, stringResource(R.string.drive_incident), actions.incident, s, secondary.align(Alignment.BottomStart).padding(start = s.dp(14)))
                }
                AnimatedVisibility(controls, secondary, enter = fadeIn(Motion.quick()), exit = fadeOut(Motion.calm())) { ButtonColumn(actions, s) }
            }
        } else {
            Column(Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.safeDrawing)) {
                // The road begins below a message that stays, but does not jump for one that is gone in a moment.
                val stays = ui.message is Message.Learning || ui.message is Message.PoorSight || ui.message is Message.Trouble || ui.message is Message.Waiting
                val measured = Modifier.onGloballyPositioned { top = it.boundsInRoot().bottom / height }
                Column(Modifier.fillMaxWidth().then(if (stays) measured else Modifier), horizontalAlignment = Alignment.CenterHorizontally) {
                    Column(
                        Modifier.fillMaxWidth().then(if (stays) Modifier else measured).padding(horizontal = s.dp(20)).padding(top = s.dp(12)),
                        verticalArrangement = Arrangement.spacedBy(s.dp(18)),
                    ) {
                        Status(ui, clock, s)
                        SpeedAndSign(ui, s, digits = 126, sign = 94)
                        UnitAndGap(ui, s)
                    }
                    Messages(ui, notice, s, Modifier.padding(horizontal = s.dp(16)).padding(top = s.dp(20)))
                }
                Spacer(Modifier.weight(1f))
                if (actions.incident != null) DriveButton(
                    Icons.record, stringResource(R.string.drive_incident), actions.incident, s, secondary.align(Alignment.End).padding(horizontal = s.dp(16)).padding(bottom = s.dp(12)),
                )
                if (extra != null) Box(Modifier.align(Alignment.CenterHorizontally).padding(horizontal = 16.dp).padding(bottom = s.dp(16))) { extra(s) }
                Column(secondary.fillMaxWidth().onGloballyPositioned { bottom = 1 - it.boundsInRoot().top / height }.padding(horizontal = 16.dp).padding(bottom = s.dp(14))) {
                    TripValues(ui, s, Modifier.padding(horizontal = s.dp(4)))
                    AnimatedVisibility(controls, enter = fadeIn(Motion.quick()) + expandVertically(Motion.quick()), exit = fadeOut(Motion.calm()) + shrinkVertically(Motion.calm())) {
                        ButtonRow(actions, s, Modifier.padding(top = s.dp(12)))
                    }
                }
            }
        }
        if (critical != null) {
            // Centred on the own car, which stands between the numbers and the buttons.
            if (wide) CriticalAlert(critical.kind, s, blockAt = Alignment.BottomStart, inner = Modifier.windowInsetsPadding(insets.only(WindowInsetsSides.Bottom)).padding(start = maxWidth * (side - buttons), bottom = s.dp(26)).fillMaxWidth().wrapContentWidth(), flat = true)
            else CriticalAlert(critical.kind, s, blockAt = BiasAlignment(0f, 0.36f))
        }
    }
}

/** Darkens (or lightens) the picture where text stands on it, so that it can be read above anything. */
@Composable
private fun BoxScope.Shade(wide: Boolean, top: Float, bottom: Float, side: Float) {
    val c = Miles.colors.scrim
    val strength = 0.72f
    val clear = c.copy(alpha = 0f)
    val m = Modifier.fillMaxSize()
    if (wide) {
        val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
        val stops = arrayOf(0f to c.copy(alpha = strength), side * 0.8f to c.copy(alpha = strength * 0.9f), (side * 1.3f).coerceAtMost(1f) to clear)
        Box(m.background(if (rtl) Brush.horizontalGradient(*stops.map { 1 - it.first to it.second }.reversed().toTypedArray()) else Brush.horizontalGradient(*stops)))
    } else {
        Box(m.background(Brush.verticalGradient(0f to c.copy(alpha = strength), top * 0.85f to c.copy(alpha = strength * 0.9f), (top * 1.25f).coerceAtMost(1f) to clear)))
        Box(m.background(Brush.verticalGradient((1 - bottom * 1.35f).coerceAtLeast(0f) to clear, (1 - bottom * 0.95f).coerceIn(0f, 1f) to c.copy(alpha = strength), 1f to c.copy(alpha = 0.9f))))
    }
}

@Composable
private fun Status(ui: DriveUi, clock: String, s: DriveScale) = Row(Modifier.fillMaxWidth().heightIn(min = s.dp(34)), Arrangement.SpaceBetween, Alignment.CenterVertically) {
    Text(clock, style = Type.driveValue(s.text(24)), color = Miles.colors.ink, maxLines = 1)
    val tag = when {
        ui.demo -> stringResource(R.string.demo_tag)
        ui.cameraOnly && ui.gpsSpeed != null -> stringResource(R.string.camera_only_gps, ui.gpsSpeed)
        ui.cameraOnly -> stringResource(R.string.camera_only)
        else -> null
    }
    if (tag != null) Text(
        tag, Modifier.clip(RoundedCornerShape(s.dp(8))).background(Miles.colors.accent).padding(horizontal = s.dp(12), vertical = s.dp(3)),
        style = Type.drive(s.text(21)), color = Miles.colors.onAccent, maxLines = 1,
    )
}

@Composable
private fun SpeedAndSign(ui: DriveUi, s: DriveScale, digits: Int, sign: Int) = Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween, Alignment.CenterVertically) {
    Speed(ui, s.digits(digits))
    if (ui.sign != null) Sign(ui.sign, s.dp(sign), Modifier.padding(end = s.dp(6)))
}

@Composable
private fun UnitAndGap(ui: DriveUi, s: DriveScale) = Row(Modifier.heightIn(min = s.dp(36)), Arrangement.spacedBy(s.dp(26)), Alignment.CenterVertically) {
    Text(format.speedUnit, Modifier.clearAndSetSemantics {}, style = Type.drive(s.text(24)), color = Miles.colors.quiet, maxLines = 1)
    if (ui.gap != null) GapLine(ui.gap, s)
}

@Composable
private fun TripValues(ui: DriveUi, s: DriveScale, modifier: Modifier = Modifier, showDistance: Boolean = true) =
    Row(modifier.fillMaxWidth(), if (showDistance) Arrangement.SpaceBetween else Arrangement.spacedBy(s.dp(28))) {
        if (ui.cost != null) TripValue(ui.cost, stringResource(R.string.trip_cost), s)
        if (ui.use != null) TripValue(ui.use.number, ui.use.unit, s)
        // Without cost and consumption there is room for the way and the time in both directions.
        if (showDistance || ui.cost == null) TripValue(ui.distance.toString(), stringResource(R.string.trip_distance), s)
        if (ui.cost == null) TripValue(ui.duration, stringResource(R.string.trip_time), s)
    }

@Composable
private fun Messages(ui: DriveUi, notice: String?, s: DriveScale, modifier: Modifier = Modifier) {
    val m = ui.message
    if (m is Message.Critical) return
    if (notice != null && m !is Message.Caution) Text(
        notice, modifier.clip(RoundedCornerShape(s.dp(18))).background(Miles.colors.panel.copy(alpha = 0.94f)).padding(horizontal = s.dp(18), vertical = s.dp(14)),
        style = Type.drive(s.text(22)), color = Miles.colors.ink,
    ) else if (m != null) MessageBand(m, s, modifier)
}

@Composable
private fun ButtonRow(actions: DriveActions, s: DriveScale, modifier: Modifier = Modifier) = Row(modifier.fillMaxWidth(), Arrangement.spacedBy(6.dp)) {
    val h = Modifier.heightIn(min = s.dp(80))
    EndButton(actions.end, s, h.weight(1.2f))
    DriveButton(Icons.view, stringResource(R.string.drive_view), actions.nextView, s, h.weight(1f))
    if (actions.headUp != null) DriveButton(Icons.headUp, stringResource(R.string.drive_head_up), actions.headUp, s, h.weight(1f))
    DriveButton(Icons.pin, stringResource(R.string.drive_destination), actions.destination, s, h.weight(1f))
}

@Composable
private fun ButtonColumn(actions: DriveActions, s: DriveScale) = Column(Modifier.width(s.dp(92)).fillMaxHeight(), Arrangement.spacedBy(s.dp(8))) {
    val h = Modifier.fillMaxWidth().weight(1f)
    DriveButton(Icons.view, stringResource(R.string.drive_view), actions.nextView, s, h)
    if (actions.headUp != null) DriveButton(Icons.headUp, stringResource(R.string.drive_head_up), actions.headUp, s, h)
    DriveButton(Icons.pin, stringResource(R.string.drive_destination), actions.destination, s, h)
    EndButton(actions.end, s, h)
}

/** Width of the numbers and of the buttons in landscape, margins included. */
private const val COLUMN = 344
private const val BUTTONS = 112
/** Share of the height in landscape where messages appear: cars far ahead stay below it. */
private const val BAND = 0.24f
private const val CONTROLS_MS = 8000L
private const val NOTICE_MS = 4000L
