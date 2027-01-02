package com.adasmiles.ui.offroad

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.WayPicture
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.digitBox
import com.adasmiles.ui.drive.DriveScale
import kotlin.math.abs

/**
 * The way and, where the camera knows it, the ground ahead. An upright phone shows them beside each other, a lying one
 * below each other, whatever else comes and goes. With the ground in the picture the line of the way steps back first:
 * on the way back arrow and distance matter more. Without an arrow it is all that is left to follow.
 */
@Composable
internal fun Surroundings(ui: OffRoadUi, way: WayPicture?, ground: GroundPicture?, s: DriveScale, modifier: Modifier) = BoxWithConstraints(modifier) {
    val upright = maxWidth > s.dp(330)
    if (!ui.sees) WayPanel(ui, way, s, upright, Modifier.fillMaxSize())
    else if (upright) Row(Modifier.fillMaxSize(), Arrangement.spacedBy(s.dp(14))) {
        WayPanel(ui, way, s, false, Modifier.weight(1f).fillMaxHeight(), drawing = !ui.way.goingBack || !ui.way.sign)
        GroundTile(ground, ui.steep, s, Modifier.weight(1f).fillMaxHeight())
    } else Column(Modifier.fillMaxSize(), Arrangement.spacedBy(s.dp(10))) {
        val narrow = s.narrow(this@BoxWithConstraints.maxWidth)
        WayText(ui.way, s, Modifier.fillMaxWidth().height(ui.way.head(s, narrow)), narrow, low = true)
        GroundTile(ground, ui.steep, s, Modifier.weight(1f).fillMaxWidth())
    }
}

/** There is something to point with. */
private val WayUi.sign get() = arrow != null || arrived
/** Height of the numbers with their arrow: beside each other, or below each other where [narrow]. */
private fun WayUi.head(s: DriveScale, narrow: Boolean) = if (!sign) maxOf(s.dp(64), 60.dp) else if (narrow) s.dp(104) + maxOf(s.dp(66), 64.dp) else s.dp(112)
/** Too narrow for arrow and number in one row. */
private fun DriveScale.narrow(width: Dp) = width < dp(235)

/** Where the drawing of the way stands: below the numbers, beside them, or nowhere. LINE: nowhere, and not even room for two lines. */
internal enum class WayLayout { BELOW, BESIDE, NONE, LINE }

/** [beside]: where the place has to stay the same whatever else comes and goes. */
internal fun DriveScale.layout(w: WayUi, width: Dp, height: Dp, beside: Boolean): WayLayout {
    val narrow = narrow(width)
    // Who gets no arrow looks for his way in the drawing, above all while he stands and the buttons take their room.
    val squeezed = !w.sign && height >= dp(LAST) && width >= numbers + dp(8 + LAST)
    return when {
        !beside && height >= w.head(this, narrow) + dp(8 + SMALLEST) -> WayLayout.BELOW
        squeezed || (beside && height >= dp(SMALLEST + 16)) -> WayLayout.BESIDE
        !w.sign && !narrow && height < dp(66) -> WayLayout.LINE
        else -> WayLayout.NONE
    }
}

/** Width of the numbers beside the drawing. */
private val DriveScale.numbers get() = dp(132).coerceAtLeast(128.dp)

/** Numbers of the way with its drawing [beside] or below them, as long as the drawing is large enough to be read. */
@Composable
private fun WayPanel(ui: OffRoadUi, way: WayPicture?, s: DriveScale, beside: Boolean, modifier: Modifier, drawing: Boolean = true) = BoxWithConstraints(modifier, Alignment.Center) {
    val w = ui.way
    val picture = @Composable { m: Modifier -> WayDrawing(way, w.leftMetres, ui.circle, ui.heading?.let { -it.toFloat() }, s, m) }
    // Without a way the ring is still a compass; without both it says nothing.
    val worth = drawing && (way != null || ui.heading != null)
    val narrow = s.narrow(maxWidth)
    val layout = s.layout(w, maxWidth, maxHeight, beside)
    when {
        worth && layout == WayLayout.BELOW -> Column(Modifier.fillMaxSize(), Arrangement.spacedBy(s.dp(8))) {
            WayText(w, s, Modifier.fillMaxWidth().height(w.head(s, narrow)), narrow, low = true)
            picture(Modifier.weight(1f).fillMaxWidth())
        }
        worth && layout == WayLayout.BESIDE -> Row(Modifier.fillMaxSize(), Arrangement.spacedBy(s.dp(8)), Alignment.CenterVertically) {
            WayText(w, s, Modifier.width(s.numbers).fillMaxHeight(), upright = true)
            picture(Modifier.weight(1f).fillMaxHeight())
        }
        layout == WayLayout.LINE -> WayText(w, s, Modifier.fillMaxSize(), upright = false, flat = true)
        else -> WayText(w, s, Modifier.fillMaxSize(), narrow)
    }
}

/** Arrow and distance on the way back; before that only how much of a way there is. [upright]: below each other. [low]: without room for a third line. [flat]: nor for a second. */
@Composable
private fun WayText(w: WayUi, s: DriveScale, modifier: Modifier, upright: Boolean, low: Boolean = false, flat: Boolean = false) {
    val p = Miles.colors
    val spoken = spoken(w)
    val m = modifier.clearAndSetSemantics { contentDescription = spoken }
    val sign = @Composable { place: Modifier ->
        if (w.arrived) Icon(Icons.flag, null, place, tint = p.accentInk) else if (w.arrow != null) BackArrow(w.arrow, w.weak, place)
    }
    val bend = @Composable {
        if (w.bend != null) {
            Icon(w.bend.sign, null, Modifier.size(s.dp(30)), tint = p.ink)
            Text(w.bend.distance.toString(), style = Type.driveValue(s.text(24)), color = p.ink, maxLines = 1, softWrap = false)
        }
    }
    val gap = Arrangement.spacedBy(s.dp(6))
    val name = @Composable {
        val id = if (w.goingBack) { if (w.estimated) R.string.way_left_about else R.string.way_left } else if (w.estimated) R.string.way_recorded_about else R.string.way_recorded
        Text(stringResource(id), style = Type.drive((17 * s.u).coerceAtLeast(16f).sp, strong = false), color = p.quiet)
    }
    val numbers = @Composable { place: Modifier ->
        Column(place, gap) {
            if (w.arrived) Text(stringResource(R.string.way_arrived), style = Type.drive(s.text(26)), color = p.ink)
            else { Big(if (w.goingBack) w.left else w.length, s); name() }
            if (!upright || !low) Row(horizontalArrangement = gap, verticalAlignment = Alignment.CenterVertically) { bend() }
        }
    }
    val square = Modifier.heightIn(max = s.dp(if (low) 104 else if (upright) 128 else 160)).aspectRatio(1f, matchHeightConstraintsFirst = true)
    if (flat) Row(m, Arrangement.spacedBy(s.dp(14)), Alignment.CenterVertically) { Big(if (w.goingBack) w.left else w.length, s); name() }
    else if (upright) Column(m, Arrangement.spacedBy(s.dp(10), Alignment.CenterVertically)) {
        if (w.sign) Row(Modifier.weight(1f, fill = false), Arrangement.spacedBy(s.dp(14)), Alignment.CenterVertically) {
            sign(square)
            if (low) Column(verticalArrangement = gap) { bend() }
        }
        numbers(Modifier)
    } else Row(m, Arrangement.spacedBy(s.dp(14)), Alignment.CenterVertically) {
        // The arrow is the larger, the more room the numbers leave.
        if (w.sign) sign(Modifier.weight(1f, fill = false).then(square))
        numbers(Modifier)
    }
}

private val BendUi.sign: ImageVector get() = if (right) Icons.bendRight else Icons.bendLeft

/** Number and unit keep their order in every language. */
@Composable
private fun Big(m: Measure?, s: DriveScale) = CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
    val p = Miles.colors
    // "23,4 km" needs the room of "410 m".
    val size = s.figure(if ((m?.number?.length ?: 0) > 3) 38 else 44)
    Row {
        Text(m?.number ?: UNKNOWN, Modifier.alignByBaseline().digitBox(size), style = Type.digits(size), color = if (m == null) p.faint else p.ink, maxLines = 1, softWrap = false)
        if (m != null) Text("\u00A0" + m.unit, Modifier.alignByBaseline(), style = Type.drive(s.text(24)), color = p.quiet, maxLines = 1, softWrap = false)
    }
}

@Composable
private fun spoken(w: WayUi): String {
    if (!w.goingBack) return stringResource(R.string.way_recorded) + ": " + (w.length ?: UNKNOWN)
    if (w.arrived) return stringResource(R.string.way_arrived)
    val left = (w.left?.toString() ?: UNKNOWN) + " " + stringResource(if (w.estimated) R.string.way_left_about else R.string.way_left)
    val a = w.arrow?.let { ((it % 360) + 540) % 360 - 180 } ?: return left
    val n = abs(a).toInt()
    return left + ". " + if (n < 10) stringResource(R.string.way_ahead) else stringResource(if (a > 0) R.string.way_turn_right else R.string.way_turn_left, n)
}

/** The smallest drawing worth looking at, and where there is nothing else to follow. */
private const val SMALLEST = 132
private const val LAST = 80
