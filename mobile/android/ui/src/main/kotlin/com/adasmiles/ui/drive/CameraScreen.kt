package com.adasmiles.ui.drive

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.absoluteOffset
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.adasmiles.contracts.EdgeSpot
import com.adasmiles.contracts.LightColour
import com.adasmiles.contracts.PhoneChips
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.SeenLight
import com.adasmiles.contracts.SeenRoadUser
import com.adasmiles.contracts.SolidBox
import com.adasmiles.contracts.Spot
import com.adasmiles.ui.Covered
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format
import com.adasmiles.ui.settings.atWork
import com.adasmiles.ui.settings.networkLine

/**
 * What the camera sees, and over it what was recognised: road users as boxes with the way they face, edges of the road and
 * traffic lights. For checking the holder: the road must be in the middle and nothing in front of the lens. Not made for
 * driving with it.
 */
@Composable
fun CameraScreen(reading: Reading?, shape: Float?, picture: @Composable (Modifier) -> Unit, covered: Covered, modifier: Modifier = Modifier) =
    BoxWithConstraints(modifier.background(Miles.colors.skyTop)) {
        val wide = maxWidth > maxHeight
        // Beside the numbers in landscape, below them in portrait, where only a very tall picture reaches the buttons.
        val room = if (wide) DpSize(maxWidth * (1 - covered.left - covered.right), maxHeight) else DpSize(maxWidth, maxHeight * (1 - covered.top))
        val place = if (wide) Modifier.absoluteOffset(x = maxWidth * covered.left) else Modifier.absoluteOffset(y = maxHeight * covered.top)
        Box(place.size(room), if (wide) Alignment.Center else Alignment.TopCenter) {
            if (shape == null || shape <= 0) {
                Text(stringResource(R.string.camera_waiting), style = Type.drive(21.sp))
                return@Box
            }
            // As large as possible without cutting anything off: boxes and picture must match.
            val w = minOf(room.width, room.height * shape)
            Box(Modifier.size(w, w / shape)) {
                picture(Modifier.fillMaxSize())
                if (reading != null) Overlay(reading)
            }
        }
    }

/** Everything that was recognised, as it lies in the picture. What the camera is not sure of is pale and dashed. */
@Composable
private fun Overlay(r: Reading) {
    val measurer = rememberTextMeasurer()
    val format: Format = format
    val style: TextStyle = Type.drive(16.sp).copy(color = Color.White)
    val back = Miles.colors.skyTop.copy(alpha = 0.75f)
    // Edges of the road go on outside of the picture.
    Canvas(Modifier.fillMaxSize().clipToBounds()) {
        for (edge in listOf(r.leftEdge, r.rightEdge)) drawEdge(edge)
        // The nearest last: it lies over the others.
        for (o in r.roadUsers.asReversed()) {
            val box = boxOf(o, size) ?: continue
            val color = if (o.inPath) NEAR else FAR
            val width = if (o.inPath) 2.5.dp else 1.5.dp
            val solid = o.solid
            if (solid == null) line(color.pale(), width, dashed = true) { addRect(box) } else drawSolid(solid, if (o.headingSure) color else color.pale(), width, dashed = !o.headingSure)
        }
        for (l in r.lights.asReversed()) drawLight(l)
        // Only what is really measured gets a number. In a row of parked cars there is room for some only: first those on our way.
        val taken = mutableListOf<Rect>()
        for (o in r.roadUsers.filter { it.reliable }.sortedBy { !it.inPath }) {
            val box = boxOf(o, size) ?: continue
            val text = measurer.measure(format.gap(o.ahead.toDouble()).toString(), style, maxLines = 1)
            val room = Size(text.size.width + 8.dp.toPx(), text.size.height.toFloat())
            val at = Offset(box.left.coerceAtMost(size.width - room.width).coerceAtLeast(0f), (box.top - room.height - 6.dp.toPx()).coerceAtLeast(0f))
            val label = Rect(at, room)
            if (taken.any { it.overlaps(label) }) continue
            taken += label
            drawRect(back, at, room)
            drawText(text, topLeft = at + Offset(4.dp.toPx(), 0f))
        }
    }
}

/** With a dark line below, so that it shows on snow and sky as well. */
private fun DrawScope.line(color: Color, width: Dp, dashed: Boolean = false, path: Path.() -> Unit) {
    val p = Path().apply(path)
    val w = width.toPx()
    val dash = if (dashed) PathEffect.dashPathEffect(floatArrayOf(3 * w, 2.5f * w)) else null
    drawPath(p, Color.Black.copy(alpha = 0.35f * color.alpha), style = Stroke(w + 2.dp.toPx(), join = StrokeJoin.Round, pathEffect = dash))
    drawPath(p, color, style = Stroke(w, join = StrokeJoin.Round, pathEffect = dash))
}

private fun Color.pale() = copy(alpha = alpha * 0.6f)
private fun DrawScope.at(s: Spot) = Offset(s.x * size.width, s.y * size.height)
private fun Path.along(points: List<Offset>, closed: Boolean = false) {
    points.forEachIndexed { i, p -> if (i == 0) moveTo(p.x, p.y) else lineTo(p.x, p.y) }
    if (closed) close()
}

/** A box on the road with the side it faces filled lightly, and an arrow in front of it. */
private fun DrawScope.drawSolid(b: SolidBox, color: Color, width: Dp, dashed: Boolean) {
    val c = b.corners.map { at(it) }
    val front = listOf(c[3], c[2], c[6], c[7])
    drawPath(Path().apply { along(front, closed = true) }, color.copy(alpha = color.alpha * 0.22f))
    line(color, width, dashed) {
        along(c.take(4), closed = true)
        along(c.drop(4), closed = true)
        for (i in 0..3) along(listOf(c[i], c[i + 4]))
    }
    val (from, to) = b.arrow.map { at(it) }
    val way = to - from
    // Of a car far ahead one could only see a knot of lines.
    if (way.getDistance() < 10.dp.toPx()) return
    // The head lies on the road as well: as wide as the front there, and half of it.
    val half = (c[2] - c[3]) * 0.22f
    val neck = from + way * 0.45f
    line(color, width, dashed) { along(listOf(from, to)); along(listOf(neck - half, to, neck + half)) }
}

private fun DrawScope.drawLight(l: SeenLight) {
    val grow = 3.dp.toPx()
    val box = Rect(l.left * size.width - grow, l.top * size.height - grow, l.right * size.width + grow, l.bottom * size.height + grow)
    val color = colorOf(l.colour)
    line(if (l.sure) color else color.pale(), if (l.ours) 2.5.dp else 1.5.dp, dashed = !l.sure) { addRect(box) }
    if (l.colour == LightColour.UNKNOWN || l.colour == LightColour.OFF) return
    // A large point beside it: the light itself is only a few pixels.
    val point = Offset(box.right + 9.dp.toPx(), box.center.y)
    drawCircle(Color.Black.copy(alpha = 0.6f), 7.dp.toPx(), point)
    drawCircle(if (l.sure) color else color.pale(), 5.dp.toPx(), point)
}

private fun colorOf(c: LightColour) = when (c) {
    LightColour.RED -> Color(0xFFFF4B3E)
    LightColour.RED_YELLOW -> Color(0xFFFF8A2B)
    LightColour.YELLOW -> Color(0xFFFFC83A)
    LightColour.GREEN -> Color(0xFF3EE08A)
    LightColour.UNKNOWN, LightColour.OFF -> Color.White
}

/** The edge of the road, with gaps at side roads. */
private fun DrawScope.drawEdge(points: List<EdgeSpot>) {
    for (part in edgeParts(points)) {
        val sure = part.first().sure >= EDGE_SURE
        line(if (sure) EDGE else EDGE.pale(), if (sure) 2.5.dp else 1.5.dp, dashed = !sure) { along(part.map { at(it.at) }) }
    }
}

/** Pieces that are drawn in one go: none goes over the mouth of a side road, and each is equally sure. */
internal fun edgeParts(points: List<EdgeSpot>): List<List<EdgeSpot>> {
    val parts = mutableListOf<MutableList<EdgeSpot>>()
    var open = true
    for (p in points.filter { it.at.x.isFinite() && it.at.y.isFinite() }) {
        val last = parts.lastOrNull()
        val same = last != null && (last.first().sure >= EDGE_SURE) == (p.sure >= EDGE_SURE)
        if (open || last == null) parts += mutableListOf(p)
        else { last += p; if (!same) parts += mutableListOf(p) }
        open = p.open
    }
    return parts.filter { it.size > 1 }
}

private val NEAR = Color(0xFF6FD0FF)
private val FAR = Color(0xE6FFFFFF)
private val EDGE = Color(0xFF9BE7C4)
private const val EDGE_SURE = 0.6f

/** Null if the box is damaged or outside of the picture. */
internal fun boxOf(o: SeenRoadUser, size: Size): Rect? {
    if (!(o.left.isFinite() && o.top.isFinite() && o.rightEdge.isFinite() && o.bottom.isFinite())) return null
    val r = Rect(o.left.coerceIn(0f, 1f) * size.width, o.top.coerceIn(0f, 1f) * size.height, o.rightEdge.coerceIn(0f, 1f) * size.width, o.bottom.coerceIn(0f, 1f) * size.height)
    return r.takeIf { it.width >= 1 && it.height >= 1 }
}

/** Learning again after the holder was moved, and on request the numbers behind the picture. */
@Composable
internal fun CameraTools(r: Reading?, numbers: Boolean, onRecalibrate: () -> Unit, s: DriveScale, chips: PhoneChips? = null, cameraOnly: Boolean = false, onCameraOnly: () -> Unit = {}) {
    val buttons = @Composable {
        DriveButton(Icons.view, stringResource(if (cameraOnly) R.string.camera_with_sensors else R.string.camera_only), onCameraOnly, s)
        DriveButton(Icons.camera, stringResource(R.string.camera_learn_again), onRecalibrate, s)
    }
    if (!numbers || r == null) Row(horizontalArrangement = Arrangement.spacedBy(s.dp(8))) { buttons() } else Row(
        Modifier.clip(RoundedCornerShape(s.dp(18))).background(Miles.colors.panel.copy(alpha = 0.94f)).padding(start = s.dp(16)), Arrangement.spacedBy(s.dp(12)), Alignment.CenterVertically,
    ) {
        val f = format
        fun degrees(x: Float) = f.number(Math.toDegrees(x.toDouble()), 1) + "°"
        val style = Type.drive(15.sp, strong = false)
        Column(Modifier.weight(1f).padding(vertical = s.dp(8))) {
            Text(stringResource(R.string.diagnosis_speed, f.number(r.fps.toDouble(), 1), f.number(r.latencyMs.toDouble()), r.tier), style = style)
            Text(stringResource(R.string.diagnosis_pose, degrees(r.posePitch), degrees(r.poseYaw), degrees(r.poseRoll), f.number(r.poseHeight.toDouble(), 2)), style = style)
            if (chips != null) for (n in atWork(chips)) Text(networkLine(n, f), style = style)
        }
        Column(verticalArrangement = Arrangement.spacedBy(s.dp(8)), horizontalAlignment = Alignment.CenterHorizontally) { buttons() }
    }
}
