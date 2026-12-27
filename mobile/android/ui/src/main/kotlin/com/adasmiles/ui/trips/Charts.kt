package com.adasmiles.ui.trips

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Type
import kotlin.math.ceil
import kotlin.math.floor
import kotlin.math.log10
import kotlin.math.pow

/** Position on a colour ramp, 0 = first colour, 1 = last one. */
fun rampColor(ramp: List<Color>, share: Float): Color {
    val x = (if (share.isFinite()) share else 0f).coerceIn(0f, 1f) * (ramp.size - 1)
    val i = floor(x).toInt().coerceAtMost(ramp.size - 2)
    return lerp(ramp[i], ramp[i + 1], x - i)
}

/** Round step that divides [span] into at most [parts]. */
fun niceStep(span: Double, parts: Int): Double {
    if (!(span > 0) || !span.isFinite()) return 1.0
    val raw = span / parts
    val ten = 10.0.pow(floor(log10(raw)))
    return ten * listOf(1.0, 2.0, 2.5, 5.0, 10.0).first { it * ten >= raw * 0.9999 }
}

/** Round values from the lowest to the highest line of an axis; both ends lie outside of the data or on it. */
fun axis(low: Double, high: Double, parts: Int): List<Double> {
    val step = niceStep(maxOf(high - low, 1e-6), parts)
    val from = floor(low / step + 1e-9) * step
    val to = maxOf(ceil(high / step - 1e-9) * step, from + step)
    return generateSequence(from) { it + step }.takeWhile { it <= to + step / 2 }.toList()
}

/** The trip drawn as a line whose colour shows a value, with start, end, scale and the place chosen in the diagrams. */
@Composable
fun RouteShape(track: RouteTrack, share: (RouteTrack.Point) -> Float?, cursor: Float?, description: String, scale: (Double) -> String, modifier: Modifier = Modifier, scaleSteps: Double = 1000.0) {
    val p = Miles.colors
    val measurer = rememberTextMeasurer()
    val small = Type.tiny.copy(color = p.quiet)
    Canvas(modifier.semantics { contentDescription = description }) {
        val edge = 26.dp.toPx()
        val below = measurer.measure(scale(1000.0), small).size.height
        val foot = below + 14.dp.toPx()
        val k = minOf((size.width - 2 * edge) / maxOf(track.width, 1f), (size.height - edge - foot - edge) / maxOf(track.height, 1f))
        val dx = (size.width - track.width * k) / 2 - track.left * k
        val dy = edge + (size.height - edge - foot - edge - track.height * k) / 2 - track.top * k
        fun place(q: RouteTrack.Point) = Offset(q.x * k + dx, q.y * k + dy)

        // A dark casing separates the line from itself where it crosses.
        val all = Path().apply { track.points.forEachIndexed { i, q -> place(q).let { if (i == 0) moveTo(it.x, it.y) else lineTo(it.x, it.y) } } }
        drawPath(all, p.skyTop, style = Stroke(10.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))
        for ((a, b) in track.points.zipWithNext()) {
            val s = share(b)
            drawLine(if (s == null) p.outline else rampColor(p.ramp, s), place(a), place(b), 5.dp.toPx(), StrokeCap.Round)
        }
        val start = place(track.points.first())
        val end = place(track.points.last())
        drawCircle(p.skyTop, 9.dp.toPx(), start); drawCircle(p.ink, 7.dp.toPx(), start, style = Stroke(3.dp.toPx()))
        drawCircle(p.skyTop, 10.dp.toPx(), end); drawCircle(p.ink, 7.dp.toPx(), end)
        if (cursor != null) place(track.at(cursor)).let { drawCircle(p.skyTop, 12.dp.toPx(), it); drawCircle(p.accentInk, 9.dp.toPx(), it); drawCircle(p.skyTop, 4.dp.toPx(), it) }

        // Scale: a round length of about 50 to 120 dp.
        val metres = niceStep(120.dp.toPx() / 2.5 / k / scaleSteps, 1) * scaleSteps
        val w = (metres * k).toFloat()
        val y = size.height - 8.dp.toPx()
        val stroke = 1.5.dp.toPx()
        drawLine(p.quiet, Offset(0f, y), Offset(w, y), stroke)
        for (x in listOf(0f, w)) drawLine(p.quiet, Offset(x, y - 5.dp.toPx()), Offset(x, y), stroke)
        drawText(measurer, scale(metres), Offset(w + 8.dp.toPx(), size.height - below), small, maxLines = 1)
    }
}

/** One line of a diagram over the way. Gaps in the data stay gaps. */
@Immutable
class Profile(val x: List<Float>, val y: List<Float?>, /** Steps such as the speed limit; null where unknown. */ val steps: List<Float?>? = null)

/**
 * Value over distance. All diagrams of a page share [cursor], so touching one shows the same place in the others and on
 * the route.
 */
@Composable
fun ProfileChart(
    profile: Profile, cursor: Float?, onCursor: (Float) -> Unit, xText: (Double) -> String, description: String, modifier: Modifier = Modifier,
    fromZero: Boolean = true, height: Dp = 150.dp, xUnit: Double = 1000.0,
) {
    val p = Miles.colors
    val measurer = rememberTextMeasurer()
    val label = Type.tiny.copy(color = p.quiet)
    val end = profile.x.lastOrNull() ?: return
    val move by rememberUpdatedState(onCursor)
    val gutter = with(LocalDensity.current) { measurer.measure("0000", label).size.width.toFloat() + 6.dp.toPx() }
    fun at(px: Float, width: Float) = ((px - gutter) / (width - gutter)).coerceIn(0f, 1f) * end
    Canvas(
        modifier.fillMaxWidth().height(height).semantics { contentDescription = description }
            .pointerInput(end) { detectTapGestures { move(at(it.x, size.width.toFloat())) } }
            .pointerInput(end) { detectHorizontalDragGestures { change, _ -> move(at(change.position.x, size.width.toFloat())); change.consume() } },
    ) {
        val values = profile.y.filterNotNull() + profile.steps.orEmpty().filterNotNull()
        if (values.isEmpty() || end <= 0) return@Canvas
        val lines = axis(if (fromZero) 0.0 else values.min().toDouble(), values.max().toDouble(), 3)
        val low = lines.first().toFloat()
        val high = lines.last().toFloat()
        val foot = measurer.measure("0", label).size.height + 5.dp.toPx()
        val head = 8.dp.toPx()
        val h = size.height - foot - head
        fun px(x: Float) = gutter + (size.width - gutter) * x / end
        fun py(y: Float) = head + h * (1 - (y - low) / (high - low))

        for (v in lines) {
            val y = py(v.toFloat())
            drawLine(p.line, Offset(gutter, y), Offset(size.width, y), 1.dp.toPx())
            val t = measurer.measure(if (v == floor(v)) v.toInt().toString() else v.toString(), label)
            drawText(t, topLeft = Offset(gutter - 6.dp.toPx() - t.size.width, y - t.size.height / 2))
        }
        val step = niceStep(end / xUnit, 4) * xUnit
        var tick = 0.0
        while (tick <= end) {
            val t = measurer.measure(xText(tick), label)
            val x = (px(tick.toFloat()) - t.size.width / 2).coerceIn(gutter, size.width - t.size.width)
            drawText(t, topLeft = Offset(x, size.height - t.size.height))
            tick += step
        }

        val line = Path()
        val area = Path()
        var open = false
        var lastX = 0f
        profile.x.forEachIndexed { i, x ->
            val y = profile.y[i]
            if (y == null) { if (open) { area.lineTo(lastX, py(low)); area.close() }; open = false } else {
                if (open) { line.lineTo(px(x), py(y)); area.lineTo(px(x), py(y)) } else { line.moveTo(px(x), py(y)); area.moveTo(px(x), py(low)); area.lineTo(px(x), py(y)) }
                open = true
                lastX = px(x)
            }
        }
        if (open) { area.lineTo(lastX, py(low)); area.close() }
        drawPath(area, Brush.verticalGradient(listOf(p.accentInk.copy(alpha = 0.26f), p.accentInk.copy(alpha = 0.04f)), head, head + h))
        drawPath(line, p.accentInk, style = Stroke(2.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))

        profile.steps?.let { steps ->
            val limit = Path()
            var drawing = false
            profile.x.forEachIndexed { i, x ->
                val y = steps[i]
                if (y == null) drawing = false else {
                    if (drawing) { limit.lineTo(px(x), py(steps[i - 1]!!)); limit.lineTo(px(x), py(y)) } else limit.moveTo(px(x), py(y))
                    drawing = true
                }
            }
            drawPath(limit, p.ink, style = Stroke(1.8.dp.toPx(), pathEffect = PathEffect.dashPathEffect(floatArrayOf(5.dp.toPx(), 4.dp.toPx()))))
        }

        if (cursor != null) {
            val x = px(cursor.coerceIn(0f, end))
            drawLine(p.ink, Offset(x, head), Offset(x, head + h), 1.5.dp.toPx())
            val i = profile.x.indexOfFirst { it >= cursor }
            profile.y.getOrNull(i)?.let { drawCircle(p.skyLow, 7.dp.toPx(), Offset(x, py(it))); drawCircle(p.accentInk, 5.dp.toPx(), Offset(x, py(it))) }
        }
    }
}

/** Colours of the route with the values at both ends. */
@Composable
fun RampBar(modifier: Modifier = Modifier) {
    val ramp = Miles.colors.ramp
    Canvas(modifier.fillMaxWidth().height(8.dp)) {
        drawRoundRect(Brush.horizontalGradient(ramp), size = Size(size.width, size.height), cornerRadius = CornerRadius(size.height / 2))
    }
}
