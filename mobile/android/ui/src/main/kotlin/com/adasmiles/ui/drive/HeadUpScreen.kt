package com.adasmiles.ui.drive

import androidx.activity.compose.LocalActivity
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.Sight
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.SwitchRow
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.digitBox
import com.adasmiles.ui.format
import kotlinx.coroutines.delay

/**
 * Reflected by the windscreen: only light on pure black, at most four things. Lying flat, the camera sees the
 * ceiling, so an old limit is not shown any more once the camera is blind. [watching]: the camera is that of another
 * phone, which stands in its holder. What it can see and how far ahead the next vehicle is, matters again.
 */
@Composable
fun HeadUpScreen(ui: DriveUi, flipped: Boolean, onExit: () -> Unit, watching: Boolean = false) = Glass(flipped, onExit) { wide, u ->
    val closing = (ui.message as? Message.Critical)?.kind ?: (ui.message as? Message.Caution)?.kind?.takeIf { it == AlertKind.CLOSING_IN || it == AlertKind.PERSON_AHEAD }
    if (closing != null) Closing(closing, u) else Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy((22 * u).dp)) {
        val blind = (ui.message as? Message.PoorSight)?.sight == Sight.BLIND
        val sign = ui.sign?.takeUnless { blind && !watching }
        val spoken = if (ui.speed == null) stringResource(R.string.speed_unknown) else stringResource(R.string.speed_spoken, ui.speed, format.speedUnit)
        val size = ((if (wide) 270 else 180) * u).sp
        val digits = @Composable { Text(ui.speed?.toString() ?: "–", Modifier.semantics { contentDescription = spoken }.digitBox(size), style = Type.digits(size), color = Color.White, maxLines = 1, softWrap = false) }
        val sized = u * if (wide) 1f else 0.9f
        val limit = @Composable { Place(watching, 150 * sized, 150 * sized) { if (sign?.kmh != null) Limit(sign, sized) } }
        if (wide) Row(horizontalArrangement = Arrangement.spacedBy((48 * u).dp), verticalAlignment = Alignment.CenterVertically) { digits(); limit() } else { digits(); limit() }
        if (watching) Place(true, 0f, 42 * u) {
            Row(horizontalArrangement = Arrangement.spacedBy((28 * u).dp), verticalAlignment = Alignment.CenterVertically) {
                if (ui.demo) Text(stringResource(R.string.demo_tag), style = Type.drive((26 * u).sp), color = GLASS_LIGHT, maxLines = 1)
                if (ui.gap?.time != null) TimeGap(ui.gap, u)
            }
        }
        val hint = ui.message?.takeUnless { !watching && (it is Message.PoorSight || it is Message.Learning) }
        Place(watching, 0f, (if (wide) 56 else 156) * u) { if (hint != null) GlassHint(hint, wide, u) }
    }
}

/** Keeps its size also while it is empty: a speed that jumps whenever something appears below it draws the eye off the road. */
@Composable
private fun Place(kept: Boolean, width: Float, height: Float, content: @Composable () -> Unit) =
    if (kept) Box(Modifier.sizeIn(minWidth = width.dp, minHeight = height.dp), contentAlignment = Alignment.TopCenter) { content() } else content()

/** The black surface of everything that the windscreen reflects. A tap anywhere ends it. */
@Composable
internal fun Glass(flipped: Boolean, onExit: () -> Unit, content: @Composable (wide: Boolean, u: Float) -> Unit) = CompositionLocalProvider(LocalDensity provides Density(LocalDensity.current.density, 1f)) {
    // Clock and battery would shine in the windscreen too.
    val window = LocalActivity.current?.window
    if (window != null) DisposableEffect(window) {
        val bars = WindowCompat.getInsetsController(window, window.decorView)
        bars.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        bars.hide(WindowInsetsCompat.Type.systemBars())
        onDispose { bars.show(WindowInsetsCompat.Type.systemBars()) }
    }
    var step by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) { while (true) { delay(SHIFT_MS); step++ } }
    val exit = stringResource(R.string.head_up_exit)
    BoxWithConstraints(Modifier.fillMaxSize().background(Color.Black).clickable(onClickLabel = exit, onClick = onExit)) {
        val wide = maxWidth > maxHeight
        val u = if (wide) minOf(maxHeight.value / 393, maxWidth.value / 852) else minOf(maxWidth.value / 393, maxHeight.value / 640)
        val shift = SHIFTS[step % SHIFTS.size]
        Box(Modifier.fillMaxSize().offset((shift.first * u).dp, (shift.second * u).dp).graphicsLayer { scaleY = if (flipped) -1f else 1f }.padding((20 * u).dp), contentAlignment = Alignment.Center) { content(wide, u) }
    }
}

/** Seconds behind the vehicle ahead. */
@Composable
private fun TimeGap(gap: GapUi, u: Float) {
    val color = if (gap.close) Miles.colors.caution else GLASS_LIGHT
    Row(horizontalArrangement = Arrangement.spacedBy((10 * u).dp), verticalAlignment = Alignment.CenterVertically) {
        Icon(Icons.vehicle, null, Modifier.size((38 * u).dp), tint = color)
        Text(gap.time.toString(), style = Type.driveValue((34 * u).sp), color = color, maxLines = 1)
    }
}

/** What only explains why warnings may be missing stays calm; what wants something from the driver is yellow. */
@Composable
private fun GlassHint(m: Message, wide: Boolean, u: Float) {
    val calm = m is Message.Info || m is Message.Learning || (m is Message.PoorSight && m.sight != Sight.BLIND)
    val color = if (calm) GLASS_LIGHT else Miles.colors.caution
    val icon = @Composable { Icon(m.words.icon, null, Modifier.size(((if (calm) 40 else 56) * u).dp), tint = color) }
    val text = @Composable { Text(stringResource(m.words.title), style = Type.drive(((if (calm) 28 else 38) * u).coerceAtLeast(if (calm) 22f else 26f).sp), color = color, textAlign = TextAlign.Center) }
    if (wide) Row(horizontalArrangement = Arrangement.spacedBy((16 * u).dp), verticalAlignment = Alignment.CenterVertically) { icon(); text() }
    else Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy((8 * u).dp)) { icon(); text() }
}

/** The number in a ring. Red only when too fast: then it is the brightest thing in the windscreen. */
@Composable
private fun Limit(sign: SignUi, u: Float) {
    val color = if (sign.warn) Color(0xFFFF4A3D) else GLASS_LIGHT
    val label = stringResource(if (sign.warn) R.string.limit_exceeded else R.string.limit_spoken, sign.kmh ?: 0)
    Box(Modifier.size((150 * u).dp).clearAndSetSemantics { contentDescription = label }, contentAlignment = Alignment.Center) {
        Canvas(Modifier.fillMaxSize()) {
            val t = size.minDimension * if (sign.warn) 0.11f else 0.05f
            drawCircle(color, (size.minDimension - t) / 2, style = Stroke(t))
        }
        val size = ((if ((sign.kmh ?: 0) >= 100) 58 else 72) * u).sp
        Text(sign.kmh.toString(), Modifier.digitBox(size), style = Type.digits(size), color = color, maxLines = 1, softWrap = false)
    }
}

@Composable
private fun Closing(kind: AlertKind, u: Float) {
    val beat = if (Miles.still) 1f else {
        val v by rememberInfiniteTransition(label = "closing").animateFloat(1f, 0.25f, infiniteRepeatable(tween(200), RepeatMode.Reverse), label = "flash")
        v
    }
    val w = Message.Critical(kind).words
    Column(Modifier.alpha(beat), horizontalAlignment = Alignment.CenterHorizontally) {
        Icon(w.icon, null, Modifier.size((220 * u).dp), tint = Color(0xFFFF4A3D))
        Text(stringResource(w.title), style = Type.drive((58 * u).sp), color = Color(0xFFFF4A3D), maxLines = 1)
    }
}

/** How to lay the phone down, and what does not work then. [onSecondPhone]: how it does work with a second one. */
@Composable
fun HeadUpHelp(flipped: Boolean, onFlipped: (Boolean) -> Unit, onStart: () -> Unit, onBack: () -> Unit, onSecondPhone: (() -> Unit)? = null) = Page(
    stringResource(R.string.head_up), onBack,
    bottom = { Button(stringResource(R.string.head_up_show), onStart, Modifier.fillMaxWidth(), icon = Icons.headUp) },
) {
    FlowRow(Modifier.fillMaxWidth(), Arrangement.spacedBy(Space.xl), Arrangement.spacedBy(Space.l), Alignment.CenterVertically) {
        LyingPhone(Modifier.widthIn(min = 260.dp).weight(1f).aspectRatio(1.9f))
        Text(stringResource(R.string.head_up_how), Modifier.widthIn(min = 260.dp).weight(1f))
    }
    Gap(Space.l)
    Note(stringResource(R.string.head_up_pause), title = stringResource(R.string.head_up_pause_title), kind = NoteKind.CAUTION, icon = Icons.camera)
    Gap(Space.m)
    if (onSecondPhone != null) ListRow(stringResource(R.string.head_up_second), detail = stringResource(R.string.head_up_second_text), icon = Icons.phone, onClick = onSecondPhone)
    SwitchRow(stringResource(R.string.head_up_flip), flipped, onFlipped, detail = stringResource(R.string.head_up_flip_detail), last = true)
    Hint(stringResource(R.string.head_up_tips), Modifier.padding(top = Space.m))
}

/** Side view: phone flat below the windscreen, the driver sees its mirror image in front of the road. [second]: another one stands in its holder. */
@Composable
internal fun LyingPhone(modifier: Modifier, second: Boolean = false) {
    val p = Miles.colors
    Canvas(modifier) {
        val w = size.width
        val h = size.height
        val line = Stroke(2.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)
        val dash = Offset(w * 0.30f, h * 0.80f)
        val glassFoot = Offset(w * 0.16f, h * 0.78f)
        val glassHead = Offset(w * 0.56f, h * 0.08f)
        val eye = Offset(w * 0.86f, h * 0.36f)
        // Dashboard
        drawPath(Path().apply { moveTo(w * 0.02f, h * 0.80f); lineTo(w * 0.54f, h * 0.80f); quadraticTo(w * 0.60f, h * 0.81f, w * 0.60f, h * 0.97f) }, p.outline, style = line)
        drawLine(p.outline, glassFoot, glassHead, 3.dp.toPx(), StrokeCap.Round)
        // Phone and its light
        drawRoundRect(p.ink, Offset(w * 0.255f, h * 0.755f), Size(w * 0.15f, h * 0.035f), CornerRadius(3.dp.toPx()))
        val from = Offset(w * 0.33f, h * 0.745f)
        val hit = Offset(w * 0.335f, h * 0.47f)
        drawLine(p.accentInk, from, hit, 2.5.dp.toPx(), StrokeCap.Round)
        drawLine(p.accentInk, hit, eye, 2.5.dp.toPx(), StrokeCap.Round)
        if (second) {
            // Upright on a foot, and what it sends to the other one
            drawLine(p.outline, Offset(w * 0.53f, h * 0.80f), Offset(w * 0.51f, h * 0.66f), 3.dp.toPx(), StrokeCap.Round)
            rotate(8f, Offset(w * 0.51f, h * 0.60f)) { drawRoundRect(p.ink, Offset(w * 0.50f, h * 0.49f), Size(w * 0.02f, h * 0.23f), CornerRadius(3.dp.toPx())) }
            for (i in 1..3) drawArc(p.accentInk, 125f, 50f, false, Offset(w * (0.50f - 0.025f * i), h * 0.64f - w * 0.025f * i), Size(w * 0.05f * i, w * 0.05f * i), style = line)
        }
        // The image seems to float outside
        drawLine(p.accentInk, hit, Offset(w * 0.09f, h * 0.525f), 1.5.dp.toPx(), StrokeCap.Round, PathEffect.dashPathEffect(floatArrayOf(6.dp.toPx(), 6.dp.toPx())))
        drawRoundRect(p.accentInk, Offset(w * 0.035f, h * 0.43f), Size(w * 0.05f, h * 0.2f), CornerRadius(4.dp.toPx()), style = line)
        // Eye
        val r = w * 0.06f
        val middle = Offset(eye.x + r, eye.y)
        drawPath(Path().apply { moveTo(middle.x - r, eye.y); quadraticTo(middle.x, eye.y - r * 1.5f, middle.x + r, eye.y); quadraticTo(middle.x, eye.y + r * 1.5f, middle.x - r, eye.y); close() }, p.ink, style = line)
        drawCircle(p.ink, r * 0.36f, middle)
    }
}

/** Small steps on a ring, so no dot of the screen shows the same bright line for hours. */
private val SHIFTS = listOf(0 to 0, 6 to 3, 8 to -2, 3 to -7, -4 to -6, -8 to 0, -5 to 6, 1 to 8)
private const val SHIFT_MS = 60_000L
private val GLASS_LIGHT = Color(0xFFD5DCE6)
