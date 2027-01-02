package com.adasmiles.ui.offroad

import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.graphics.drawscope.withTransform
import androidx.compose.ui.graphics.vector.rememberVectorPainter
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import com.adasmiles.contracts.WayPicture
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.drive.DriveScale
import com.adasmiles.ui.format
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

/**
 * The recorded way from above, turned so that ahead is up, with the car in the middle. A ring of a round distance gives
 * the size and carries the sign for north. [left]: metres still to go back; that part is drawn strongly, and detours that do not
 * lead there stay pale.
 * [circle]: how far the own place may be off. [north]: degrees clockwise from the nose of the car.
 * While nobody knows where its nose points, north is up as on a map, or the picture stays as it was, and the car is only a dot.
 */
@Composable
fun WayDrawing(way: WayPicture?, left: Float?, circle: Float?, north: Float?, s: DriveScale, modifier: Modifier = Modifier) {
    val p = Miles.colors
    val f = format
    val measurer = rememberTextMeasurer()
    val small = Type.drive(s.text(21)).copy(color = p.quiet)
    val flag = rememberVectorPainter(Icons.flag)
    val scale = remember { RingChoice() }
    val ring = scale.of(way, left != null, if (f.miles) YARD else 1f)
    // Between two pictures of the way the car moves and turns on evenly.
    val x = glide(way?.carX ?: 0f)
    val y = glide(way?.carY ?: 0f)
    val turn = way?.carHeading
    val heading = glide(unwound(turn ?: way?.north ?: Float.NaN))
    val up = north.takeIf { way == null || turn != null } ?: way?.north?.let { if (turn == null) 0f else it - turn }
    val n = glide(unwound(up ?: 0f))
    val all = remember(way) { IntArray(way?.run { minOf(this.x.size, this.y.size) } ?: 0) { it } }
    val ahead = remember(way, left) { if (way != null && left != null) homeward(way, left) else null }
    Canvas(modifier) {
        // In a small ring the signs are smaller too, or they would cover the way.
        val z = (size.minDimension / s.dp(FULL).toPx()).coerceIn(0.7f, 1f)
        val badge = s.dp(15).toPx() * z
        val r = size.minDimension / 2 - badge - 1.dp.toPx()
        if (r <= badge) return@Canvas
        val c = center
        val k = r / ring
        val fine = s.dp(2).toPx()
        if (circle != null && circle * k > s.dp(16).toPx()) {
            drawCircle(p.accentInk.copy(alpha = 0.16f), circle * k, c)
            drawCircle(p.accentInk.copy(alpha = 0.7f), circle * k, c, style = Stroke(fine, pathEffect = PathEffect.dashPathEffect(floatArrayOf(4 * fine, 3 * fine))))
        }
        drawCircle(p.outline, r, c, style = Stroke(fine))
        if (way != null) clipPath(Path().apply { addOval(Rect(c, r)) }) {
            way(way, all, ahead, x, y, heading, c, k, s, p.skyTop, p.accentInk, p.outline)
        }
        if (way != null && way.x.isNotEmpty()) {
            val start = place(way.x[0] - x, way.y[0] - y, heading, c, k)
            val round = s.dp(17).toPx() * z
            // Hidden below the own car once it is there.
            if ((start - c).getDistance() in round * 1.4f..r + badge / 2) {
                drawCircle(p.ink, round, start)
                val icon = round * 1.35f
                translate(start.x - icon / 2, start.y - icon / 2) { with(flag) { draw(Size(icon, icon), colorFilter = ColorFilter.tint(p.skyTop)) } }
            }
        }
        // Distance of the ring, at its foot or beside it where the sign for north stands; always beside a small one, if there is room.
        if (way != null) {
            val text = measurer.measure(f.shortDistance(ring.toDouble()).toString(), small, maxLines = 1)
            val north = Math.toRadians(n.toDouble())
            val sign = Offset(c.x + r * sin(north).toFloat(), c.y - r * cos(north).toFloat())
            val at = listOf(0.0, 50.0, -50.0).map { turn ->
                val a = Math.toRadians(turn)
                Offset((c.x + r * sin(a).toFloat() - text.size.width / 2f).coerceIn(0f, maxOf(0f, size.width - text.size.width)), c.y + r * cos(a).toFloat() - text.size.height / 2f)
            }.let { places ->
                places.firstOrNull { up == null || abs(it.x + text.size.width / 2f - sign.x) > text.size.width / 2f + badge * 1.2f || abs(it.y + text.size.height / 2f - sign.y) > text.size.height / 2f + badge } ?: places[0]
            }.let { if (z < 1 && c.x - r - badge > text.size.width) Offset(c.x - r - badge - text.size.width, size.height - text.size.height) else it }
            val edge = s.dp(6).toPx()
            drawRoundRect(p.skyTop, Offset(at.x - edge, at.y), Size(text.size.width + 2 * edge, text.size.height.toFloat()), CornerRadius(edge))
            drawText(text, topLeft = at)
        }
        if (up != null) rotate(n, c) {
            val top = Offset(c.x, c.y - r)
            drawCircle(p.ink, badge, top)
            val letter = measurer.measure("N", small.copy(color = p.skyTop, fontSize = small.fontSize * z), maxLines = 1)
            drawText(letter, topLeft = Offset(top.x - letter.size.width / 2f, top.y - letter.size.height / 2f))
        }
        if (way == null || turn != null) car(c, s.dp(15).toPx() * z, s, p.ink, p.skyTop) else { drawCircle(p.skyTop, s.dp(15).toPx(), c); drawCircle(p.ink, s.dp(11).toPx(), c) }
    }
}

/** Where a place lies in the picture, given in metres from the car in the axes of the way. */
internal fun place(dx: Float, dy: Float, heading: Float, c: Offset, k: Float): Offset {
    val a = Math.toRadians(heading.toDouble())
    val ahead = dx * cos(a) + dy * sin(a)
    val right = dy * cos(a) - dx * sin(a)
    return Offset(c.x + (right * k).toFloat(), c.y - (ahead * k).toFloat())
}

/** [ahead]: numbers of the points still to go, drawn strongly; null = all of them. */
private fun DrawScope.way(w: WayPicture, all: IntArray, ahead: IntArray?, carX: Float, carY: Float, heading: Float, c: Offset, k: Float, s: DriveScale, casing: Color, strong: Color, pale: Color) {
    if (all.size < 2) return
    // A day's way has many thousand points, and this runs with every frame: only what can be seen is drawn.
    val reach = size.minDimension / k
    fun near(i: Int) = abs(w.x[i] - carX) < reach && abs(w.y[i] - carY) < reach
    // Everything lies in metres with x to the right; turned so that ahead points up.
    withTransform({ translate(c.x, c.y); rotate(-90f - heading, Offset.Zero); scale(k, k, Offset.Zero); translate(-carX, -carY) }) {
        fun line(points: IntArray, guessed: Boolean) = Path().apply {
            var on = false
            for (k in 1 until points.size) {
                val i = points[k]
                val ours = near(i) && !w.gap.getOrElse(i) { false } && w.estimated.getOrElse(i) { false } == guessed
                if (ours && !on) moveTo(w.x[points[k - 1]], w.y[points[k - 1]])
                if (ours) lineTo(w.x[i], w.y[i])
                on = ours
            }
        }
        val dot = s.dp(9).toPx() / k
        val dashes = PathEffect.dashPathEffect(floatArrayOf(dot, dot * 0.7f))
        // What lies ahead covers the whole.
        for ((points, color) in if (ahead == null) listOf(all to strong) else listOf(all to pale, ahead to strong)) {
            val width = s.dp(if (color == strong) 9 else 5).toPx() / k
            val sure = line(points, false)
            val guessed = line(points, true)
            // A casing separates the line from itself where it crosses.
            for (l in listOf(sure, guessed)) drawPath(l, casing, style = Stroke(width + s.dp(5).toPx() / k, cap = StrokeCap.Round, join = StrokeJoin.Round))
            drawPath(sure, color, style = Stroke(width, cap = StrokeCap.Round, join = StrokeJoin.Round))
            drawPath(guessed, color, style = Stroke(width, join = StrokeJoin.Round, pathEffect = dashes))
        }
    }
}

/** Numbers of the points that lead home, from the start as far as [metres] of way. Where a detour is left out the line goes straight on. */
internal fun homeward(w: WayPicture, metres: Float): IntArray {
    val n = minOf(w.x.size, w.y.size)
    val all = (0 until n).filter { w.home.getOrElse(it) { false } }.ifEmpty { (0 until n).toList() }
    var sum = 0f
    var count = minOf(1, all.size)
    while (count < all.size && sum < metres) {
        sum += hypot(w.x[all[count]] - w.x[all[count - 1]], w.y[all[count]] - w.y[all[count - 1]])
        count++
    }
    return IntArray(count) { all[it] }
}

/** The own car: always in the middle, always pointing up. */
private fun DrawScope.car(c: Offset, a: Float, s: DriveScale, ink: Color, casing: Color) {
    val shape = Path().apply { moveTo(c.x, c.y - a * 1.15f); lineTo(c.x + a * 0.85f, c.y + a); lineTo(c.x, c.y + a * 0.55f); lineTo(c.x - a * 0.85f, c.y + a); close() }
    drawPath(shape, casing, style = Stroke(s.dp(8).toPx(), join = StrokeJoin.Round))
    drawPath(shape, ink)
    drawPath(shape, ink, style = Stroke(s.dp(2).toPx(), join = StrokeJoin.Round))
}

/** Chooses the round distance of the ring: all of a short way, the surroundings of a long one. It changes only when it has to. */
internal class RingChoice {
    private var ring = RINGS.first()

    /** In metres. [unit]: length of the unit that is round. */
    fun of(way: WayPicture?, back: Boolean, unit: Float = 1f): Float {
        if (way == null) return ring * unit
        var far = 0f
        for (i in 0 until minOf(way.x.size, way.y.size)) hypot(way.x[i] - way.carX, way.y[i] - way.carY).let { if (it.isFinite() && it > far) far = it }
        far /= unit
        // Going back, the next bends matter more than the whole.
        val most = if (back) 200f else 1000f
        val fitting = RINGS.first { it >= far || it >= most }
        // Smaller only when the way is well inside.
        if (fitting > ring || ring > most || far < fitting * 0.8f) ring = fitting
        return ring * unit
    }

    companion object { val RINGS = listOf(50f, 100f, 200f, 300f, 500f, 700f, 1000f) }
}

/** The direction to steer for, as large as the place allows. [weak]: only an outline, because it rests on a guess. */
@Composable
fun BackArrow(degrees: Float, weak: Boolean, modifier: Modifier = Modifier) {
    val p = Miles.colors
    val angle = glide(unwound(degrees))
    Canvas(modifier) {
        val r = size.minDimension / 2
        rotate(angle) {
            val c = center
            val shape = Path().apply {
                moveTo(c.x, c.y - r * 0.92f); lineTo(c.x + r * 0.74f, c.y - r * 0.02f); lineTo(c.x + r * 0.30f, c.y - r * 0.02f); lineTo(c.x + r * 0.30f, c.y + r * 0.86f)
                lineTo(c.x - r * 0.30f, c.y + r * 0.86f); lineTo(c.x - r * 0.30f, c.y - r * 0.02f); lineTo(c.x - r * 0.74f, c.y - r * 0.02f); close()
            }
            if (!weak) drawPath(shape, p.accentInk)
            drawPath(shape, p.accentInk, style = Stroke(r * 0.09f, join = StrokeJoin.Round))
        }
    }
}

private const val YARD = 0.9144f
/** From this size on everything in the ring has its full size. */
private const val FULL = 132

@Composable
private fun glide(target: Float): Float {
    val v by animateFloatAsState(target, if (Miles.still) snap() else tween(250, easing = LinearEasing), label = "way")
    return v
}

private class Turns { var last = 0f }

/** The same direction without a jump at the end of the circle: from 350 to 10 degrees it goes on to 370. */
@Composable
private fun unwound(degrees: Float): Float {
    val turns = remember { Turns() }
    turns.last = unwind(turns.last, degrees)
    return turns.last
}

internal fun unwind(last: Float, next: Float): Float {
    if (!next.isFinite()) return last
    val step = (next - last).mod(360f)
    return last + if (step > 180) step - 360 else step
}
