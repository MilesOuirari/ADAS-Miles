package com.adasmiles.ui.drive

import android.view.accessibility.AccessibilityManager
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.getSystemService
import com.adasmiles.contracts.AlertKind
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.LimitSign
import com.adasmiles.ui.design.Meter
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.digitBox
import com.adasmiles.ui.format
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

/**
 * Sizes of the drive screen follow the window, not the font setting. Nothing that informs the driver gets smaller
 * than [READABLE]: at 70 cm that is 12 minutes of arc, the lower limit of ISO 15008.
 */
class DriveScale(val u: Float) {
    fun dp(v: Int): Dp = (v * u).dp
    fun text(v: Int): TextUnit = maxOf(READABLE, v * u).sp
    fun digits(v: Int): TextUnit = maxOf(72f, v * u).sp
    /** A large number that stands beside others. */
    fun figure(v: Int): TextUnit = maxOf(38f, v * u).sp

    companion object {
        const val READABLE = 21f
        fun of(width: Dp, height: Dp) = DriveScale(
            (if (width > height) minOf(height.value / 393, width.value / 800) else minOf(width.value / 393, height.value / 780)).coerceIn(0.8f, 1.9f),
        )
    }
}

@Composable
fun Speed(ui: DriveUi, size: TextUnit, modifier: Modifier = Modifier) {
    val p = Miles.colors
    val unit = format.speedUnit
    val spoken = if (ui.speed == null) stringResource(R.string.speed_unknown) else stringResource(R.string.speed_spoken, ui.speed, unit)
    Text(
        ui.speed?.toString() ?: "–", modifier.semantics { contentDescription = spoken }.digitBox(size), style = Type.digits(size),
        color = if (ui.speed == null) p.faint else if (ui.tooFast) p.cautionInk else p.ink, maxLines = 1, softWrap = false,
    )
}

@Composable
fun Sign(sign: SignUi, size: Dp, modifier: Modifier = Modifier) {
    // The number belongs to the road sign. Somebody who reads miles must see that it means kilometres.
    val foreign = format.miles && sign.kmh != null
    val label = when {
        sign.kmh == null -> stringResource(R.string.limit_ended)
        sign.wetOnly -> stringResource(R.string.limit_wet, sign.kmh)
        sign.warn -> stringResource(R.string.limit_exceeded, sign.kmh)
        else -> stringResource(R.string.limit_spoken, sign.kmh)
    }
    LimitSign(sign.kmh, size, label, modifier, sign.wetOnly, sign.warn, if (foreign) "km/h" else null)
}

/** Vehicle ahead: distance and time gap. */
@Composable
fun GapLine(gap: GapUi, s: DriveScale, modifier: Modifier = Modifier) {
    val color = if (gap.close) Miles.colors.cautionInk else Miles.colors.ink
    val spoken = stringResource(R.string.gap_spoken, gap.distance.toString()) + (gap.time?.let { ", $it" } ?: "")
    Row(modifier.clearAndSetSemantics { contentDescription = spoken }, Arrangement.spacedBy(s.dp(10)), Alignment.CenterVertically) {
        Icon(Icons.vehicle, null, Modifier.size(s.dp(30)), tint = color)
        Text(gap.distance.toString(), Modifier.padding(end = s.dp(6)), style = Type.driveValue(s.text(28)), color = color, maxLines = 1)
        if (gap.time != null) Text(gap.time.toString(), style = Type.driveValue(s.text(28)), color = color, maxLines = 1)
    }
}

/** The message that is due, except the critical one. */
@Composable
fun MessageBand(message: Message, s: DriveScale, modifier: Modifier = Modifier, slim: Boolean = false) {
    val w = message.words
    Band(
        w.icon, stringResource(w.title), w.detail?.let { stringResource(it) }, s, modifier, loud = message is Message.Caution, worry = message is Message.Trouble || message is Message.PoorSight,
        progress = (message as? Message.Learning)?.progress, slim = slim,
    )
}

/** One thing to say, with its sign. [loud]: wants something from the driver now. [worry]: something is missing. [slim]: for a narrow place, where the lines need the room below the sign. */
@Composable
internal fun Band(icon: ImageVector, title: String, detail: String?, s: DriveScale, modifier: Modifier = Modifier, loud: Boolean = false, worry: Boolean = false, progress: Float? = null, slim: Boolean = false) {
    val p = Miles.colors
    val ink = if (loud) p.onCaution else p.ink
    val sign = @Composable { Icon(icon, null, Modifier.size(s.dp(if (slim) { if (loud) 40 else 28 } else if (loud) 48 else 34)), tint = if (loud) p.onCaution else if (worry) p.cautionInk else p.accentInk) }
    val name = @Composable { Text(title, style = Type.drive(s.text(if (loud) 28 else 22)), color = ink) }
    Row(
        modifier.clip(RoundedCornerShape(s.dp(18))).background(if (loud) p.caution else p.panel.copy(alpha = 0.94f))
            .semantics(mergeDescendants = true) { liveRegion = if (loud) LiveRegionMode.Assertive else LiveRegionMode.Polite }
            .padding(horizontal = s.dp(if (slim) 14 else 18), vertical = s.dp(if (loud) 16 else 12)),
        Arrangement.spacedBy(s.dp(14)), Alignment.CenterVertically,
    ) {
        if (!slim) sign()
        Column(Modifier.weight(1f, fill = false), Arrangement.spacedBy(s.dp(2))) {
            if (slim) Row(horizontalArrangement = Arrangement.spacedBy(s.dp(10)), verticalAlignment = Alignment.CenterVertically) { sign(); name() } else name()
            if (progress != null) Meter(progress, Modifier.widthIn(max = s.dp(220)).padding(vertical = s.dp(6)), height = s.dp(6))
            if (detail != null) Text(detail, style = Type.drive(s.text(20), strong = false), color = if (loud) ink else p.quiet)
        }
    }
}

/**
 * Red frame around everything, a large sign and one word. The block lies on the own car: the road ahead with
 * whatever is dangerous there stays in sight.
 */
@Composable
fun CriticalAlert(kind: AlertKind, s: DriveScale, modifier: Modifier = Modifier, blockAt: Alignment = Alignment.Center, inner: Modifier = Modifier, flat: Boolean = false) {
    val p = Miles.colors
    val w = Message.Critical(kind).words
    Box(
        modifier.fillMaxSize().drawWithContent {
            val t = s.dp(16).toPx()
            drawRect(p.alarmGlow, Offset(t / 2, t / 2), Size(size.width - t, size.height - t), style = Stroke(t))
            drawContent()
        },
    ) {
        val block = inner.align(blockAt).clip(RoundedCornerShape(s.dp(28))).background(p.alarm).semantics(mergeDescendants = true) { liveRegion = LiveRegionMode.Assertive }
        val word = @Composable { Text(stringResource(w.title), style = Type.drive(s.text(46)), color = p.onAlarm, maxLines = 1, softWrap = false) }
        if (flat) Row(block.padding(horizontal = s.dp(26), vertical = s.dp(8)), Arrangement.spacedBy(s.dp(18)), Alignment.CenterVertically) {
            Icon(w.icon, null, Modifier.size(s.dp(96)), tint = p.onAlarm)
            word()
        } else Column(block.padding(horizontal = s.dp(34), vertical = s.dp(20)), horizontalAlignment = Alignment.CenterHorizontally) {
            Icon(w.icon, null, Modifier.size(s.dp(132)), tint = p.onAlarm)
            word()
        }
    }
}

/** Red light from the edges, seen even when looking past the phone. Belongs behind the numbers, which stay as they are. */
@Composable
fun AlarmLight(modifier: Modifier = Modifier) {
    val glow = Miles.colors.alarmGlow
    val beat = if (Miles.still) 1f else {
        val v by rememberInfiniteTransition(label = "alarm").animateFloat(1f, 0.55f, infiniteRepeatable(tween(260), RepeatMode.Reverse), label = "beat")
        v
    }
    Canvas(modifier.fillMaxSize()) {
        val depth = size.minDimension * 0.22f
        val c = glow.copy(alpha = 0.6f * beat)
        drawRect(Brush.verticalGradient(listOf(c, Color.Transparent), 0f, depth))
        drawRect(Brush.verticalGradient(listOf(Color.Transparent, c), size.height - depth, size.height))
        drawRect(Brush.horizontalGradient(listOf(c, Color.Transparent), 0f, depth))
        drawRect(Brush.horizontalGradient(listOf(Color.Transparent, c), size.width - depth, size.width))
    }
}

/** Value with a short name below it. */
@Composable
fun TripValue(value: String, name: String, s: DriveScale, modifier: Modifier = Modifier) = Column(modifier.semantics(mergeDescendants = true) {}) {
    Text(value, style = Type.driveValue(s.text(26)), color = Miles.colors.ink, maxLines = 1, softWrap = false)
    Text(name, style = Type.drive((16 * s.u).coerceAtLeast(15f).sp, strong = false), color = Miles.colors.quiet, maxLines = 1, softWrap = false)
}

/** [on]: for something that stays on until the next touch; null = a button that only does something. [edge]: room beside the word, less of it where five have to fit. */
@Composable
fun DriveButton(icon: ImageVector, label: String, onClick: () -> Unit, s: DriveScale, modifier: Modifier = Modifier, on: Boolean? = null, edge: Int = EDGE) {
    val p = Miles.colors
    val ink = if (on == true) p.onAccent else p.ink
    Column(
        modifier.sizeIn(minWidth = Space.driveTouch, minHeight = Space.driveTouch).clip(RoundedCornerShape(s.dp(18)))
            .background(if (on == true) p.accent else p.panel.copy(alpha = 0.94f)).border(Space.hair, p.line, RoundedCornerShape(s.dp(18)))
            .then(if (on == null) Modifier.clickable(role = Role.Button, onClick = onClick) else Modifier.toggleable(on, role = Role.Switch) { onClick() })
            .padding(horizontal = s.dp(edge), vertical = s.dp(8)),
        Arrangement.spacedBy(s.dp(3), Alignment.CenterVertically), Alignment.CenterHorizontally,
    ) {
        Icon(icon, null, Modifier.size(s.dp(32)), tint = ink)
        Text(label, style = Type.drive((15 * s.u).coerceAtLeast(14f).sp), color = ink, maxLines = 1, softWrap = false)
    }
}

/**
 * True while the buttons are there: always while standing, otherwise for some seconds after the last of the [touches].
 * With a screen reader they always stay.
 */
@Composable
internal fun controlsShown(standing: Boolean, touches: Int): Boolean {
    var shown by remember { mutableStateOf(true) }
    val exploring = LocalContext.current.getSystemService<AccessibilityManager>()?.isTouchExplorationEnabled == true
    LaunchedEffect(touches, standing) {
        shown = true
        // In front of a red light there is time to press something; with a screen reader there always has to be.
        if (!standing && !exploring) { delay(CONTROLS_MS); shown = false }
    }
    return shown
}

/** Ends the drive after a long press, or after a second tap within a few seconds. One touch by mistake does nothing. */
@Composable
fun EndButton(onEnd: () -> Unit, s: DriveScale, modifier: Modifier = Modifier, edge: Int = EDGE) {
    val p = Miles.colors
    var armed by remember { mutableStateOf(false) }
    val filled = remember { Animatable(0f) }
    val scope = rememberCoroutineScope()
    val end by rememberUpdatedState(onEnd)
    LaunchedEffect(armed) { if (armed) { delay(ARMED_MS); armed = false } }
    fun tapped() { if (armed) { armed = false; end() } else armed = true }
    val label = stringResource(if (armed) R.string.drive_end_again else R.string.drive_end)
    val hint = stringResource(R.string.drive_end_hint)
    Column(
        modifier.sizeIn(minWidth = Space.driveTouch, minHeight = Space.driveTouch).clip(RoundedCornerShape(s.dp(18)))
            .background(if (armed) p.alarm else p.panel.copy(alpha = 0.94f)).border(Space.hair, p.line, RoundedCornerShape(s.dp(18)))
            .drawWithContent {
                val w = size.width * filled.value
                val x = if (layoutDirection == LayoutDirection.Rtl) size.width - w else 0f
                drawRect(p.alarm, Offset(x, 0f), Size(w, size.height))
                drawContent()
            }
            .clearAndSetSemantics { role = Role.Button; contentDescription = "$label. $hint"; onClick { tapped(); true } }
            .pointerInput(Unit) {
                detectTapGestures(onPress = {
                    val fill = scope.launch { filled.animateTo(1f, tween(HOLD_MS.toInt(), easing = LinearEasing)) }
                    // The time decides, not the animation: that one is over at once when animations are switched off.
                    val released = withTimeoutOrNull(HOLD_MS) { tryAwaitRelease() }
                    fill.cancel()
                    scope.launch { filled.snapTo(0f) }
                    when (released) { null -> { armed = false; end() }; true -> tapped(); false -> Unit }
                })
            }.padding(horizontal = s.dp(edge), vertical = s.dp(8)),
        Arrangement.spacedBy(s.dp(3), Alignment.CenterVertically), Alignment.CenterHorizontally,
    ) {
        val ink = if (armed) p.onAlarm else p.ink
        Icon(Icons.stop, null, Modifier.size(s.dp(32)), tint = ink)
        Text(label, style = Type.drive((15 * s.u).coerceAtLeast(14f).sp), color = ink, textAlign = TextAlign.Center, maxLines = 2)
    }
}

private const val CONTROLS_MS = 8000L
private const val EDGE = 6
private const val HOLD_MS = 900L
private const val ARMED_MS = 4000L
