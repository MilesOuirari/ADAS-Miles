package com.adasmiles.ui.cars

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringArrayResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.Energy
import com.adasmiles.trip.CarCatalogue
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Field
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.format

val Energy.label: Int
    get() = when (this) {
        Energy.PETROL -> R.string.energy_petrol
        Energy.DIESEL -> R.string.energy_diesel
        Energy.HYBRID -> R.string.energy_hybrid
        Energy.LPG -> R.string.energy_lpg
        Energy.ELECTRIC -> R.string.energy_electric
    }

/** Search in the list of common cars. The list belongs to the trip module; this is the only place that shows it. */
@Composable
fun CarSearch(onChoose: (CarCatalogue.Entry, german: Boolean) -> Unit, modifier: Modifier = Modifier) {
    var query by rememberSaveable { mutableStateOf("") }
    val german = LocalConfiguration.current.locales[0].language == "de"
    val found = remember(query) { CarCatalogue.search(query, if (query.isBlank()) 6 else 12) }
    val format = format
    Column(modifier) {
        Field(query, { query = it }, stringResource(R.string.car_search), hint = stringResource(R.string.car_search_hint))
        Gap(Space.s)
        if (found.isEmpty()) Hint(stringResource(R.string.car_search_none), Modifier.padding(vertical = Space.m))
        for (e in found) ListRow(
            e.title(german), detail = listOf(e.years, if (e.brand.isEmpty()) "" else stringResource(e.energy.label), stringResource(R.string.car_power, e.powerKw.toString())).filter { it.isNotBlank() }.joinToString(", "),
            icon = if (e.energy == Energy.ELECTRIC) Icons.plug else Icons.car, onClick = { onChoose(e, german) }, last = e === found.last(),
        )
    }
}

/** The three measurements the camera needs, each with a drawing that shows where to hold the tape. */
@Composable
fun Measurements(form: CarForm) {
    val right by form.offsetRight.collectAsStateWithLifecycle()
    Measurement(form, CarForm.Item.WIDTH, R.string.measure_width, R.string.measure_width_how) { drawFront(it, Mark.WIDTH) }
    Gap(Space.xl)
    Measurement(form, CarForm.Item.BUMPER, R.string.measure_bumper, R.string.measure_bumper_how) { drawSide(it) }
    Gap(Space.xl)
    Measurement(form, CarForm.Item.OFFSET, R.string.measure_offset, R.string.measure_offset_how) { drawFront(it, if (right) Mark.RIGHT else Mark.LEFT) }
    Gap(Space.m)
    Choice(listOf(false, true), right, { stringResource(if (it) R.string.measure_right else R.string.measure_left) }, { form.set("right", it) })
}

@Composable
private fun Measurement(form: CarForm, item: CarForm.Item, title: Int, how: Int, draw: DrawScope.(DrawingInk) -> Unit) {
    val text by form.item(item).collectAsStateWithLifecycle()
    val p = Miles.colors
    val ink = DrawingInk(p.quiet, p.accentInk, p.ink)
    FlowRow(Modifier.fillMaxWidth(), Arrangement.spacedBy(Space.xl), Arrangement.spacedBy(Space.s), Alignment.CenterVertically) {
        Canvas(Modifier.widthIn(min = 260.dp).weight(1f).aspectRatio(2.4f)) { draw(ink) }
        Field(
            text, { form.set(item, it) }, stringResource(title), Modifier.widthIn(min = 260.dp).weight(1f), suffix = "cm", hint = stringResource(how), number = true,
            error = if (form.error(item)) format.let { f -> stringResource(R.string.field_range, f.plain(item.from * 100, 0), f.plain(item.to * 100, 0)) } else null,
        )
    }
}

private class DrawingInk(val line: Color, val mark: Color, val strong: Color)
private enum class Mark { WIDTH, LEFT, RIGHT }

/** Car seen from behind, because left and right are meant as the driver sees them. */
private fun DrawScope.drawFront(ink: DrawingInk, mark: Mark) {
    val u = size.height / 100
    val cx = size.width / 2
    val line = Stroke(2.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)
    fun x(v: Float) = cx + v * u
    fun y(v: Float) = v * u
    val body = Path().apply {
        moveTo(x(-52f), y(72f)); lineTo(x(-54f), y(46f)); quadraticTo(x(-53f), y(38f), x(-44f), y(35f))
        lineTo(x(-34f), y(14f)); quadraticTo(x(-32f), y(9f), x(-26f), y(8f)); lineTo(x(26f), y(8f)); quadraticTo(x(32f), y(9f), x(34f), y(14f))
        lineTo(x(44f), y(35f)); quadraticTo(x(53f), y(38f), x(54f), y(46f)); lineTo(x(52f), y(72f)); close()
    }
    drawPath(body, ink.line, style = line)
    drawPath(Path().apply { moveTo(x(-37f), y(33f)); lineTo(x(-29f), y(15f)); lineTo(x(29f), y(15f)); lineTo(x(37f), y(33f)); close() }, ink.line, style = line)
    // Mirrors do not count for the width.
    for (side in intArrayOf(-1, 1)) {
        drawRoundRect(ink.line, Offset(x(if (side < 0) -66f else 56f), y(27f)), Size(10 * u, 8 * u), CornerRadius(3 * u), line)
        drawRoundRect(ink.line, Offset(x(if (side < 0) -46f else 32f), y(72f)), Size(14 * u, 9 * u), CornerRadius(2 * u), line)
        drawRoundRect(ink.line, Offset(x(if (side < 0) -48f else 32f), y(47f)), Size(16 * u, 7 * u), CornerRadius(2 * u), line)
    }
    if (mark == Mark.WIDTH) measure(ink, Offset(x(-54f), y(92f)), Offset(x(54f), y(92f)), from = y(74f))
    else {
        val phone = if (mark == Mark.LEFT) -13f else 13f
        drawLine(ink.line, Offset(cx, y(4f)), Offset(cx, y(90f)), 1.dp.toPx(), pathEffect = PathEffect.dashPathEffect(floatArrayOf(4.dp.toPx(), 4.dp.toPx())))
        drawRoundRect(ink.strong, Offset(x(phone - 7f), y(20f)), Size(14 * u, 7.5f * u), CornerRadius(1.5f * u))
        measure(ink, Offset(cx, y(92f)), Offset(x(phone), y(92f)), from = y(30f))
    }
}

/** Car from the side: from the lens on the windscreen forward to the bumper. */
private fun DrawScope.drawSide(ink: DrawingInk) {
    val u = size.height / 100
    val left = size.width / 2 - 105 * u
    val line = Stroke(2.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)
    fun x(v: Float) = left + v * u
    fun y(v: Float) = v * u
    val body = Path().apply {
        moveTo(x(6f), y(66f)); lineTo(x(5f), y(46f)); quadraticTo(x(6f), y(38f), x(18f), y(36f)); lineTo(x(30f), y(34f))
        quadraticTo(x(52f), y(10f), x(74f), y(9f)); lineTo(x(104f), y(9f)); quadraticTo(x(126f), y(12f), x(146f), y(34f))
        quadraticTo(x(186f), y(37f), x(198f), y(48f)); quadraticTo(x(204f), y(55f), x(203f), y(66f))
        lineTo(x(180f), y(66f)); moveTo(x(144f), y(66f)); lineTo(x(66f), y(66f)); moveTo(x(30f), y(66f)); lineTo(x(6f), y(66f))
    }
    drawPath(body, ink.line, style = line)
    drawPath(Path().apply { moveTo(x(44f), y(33f)); quadraticTo(x(60f), y(16f), x(76f), y(15f)); lineTo(x(102f), y(15f)); quadraticTo(x(120f), y(18f), x(135f), y(33f)); close() }, ink.line, style = line)
    for (w in floatArrayOf(48f, 162f)) { drawCircle(ink.line, 16 * u, Offset(x(w), y(66f)), style = line); drawCircle(ink.line, 6 * u, Offset(x(w), y(66f)), style = line) }
    // Phone behind the windscreen, tilted like the glass
    drawLine(ink.strong, Offset(x(114f), y(20f)), Offset(x(117f), y(31f)), 5 * u, StrokeCap.Round)
    measure(ink, Offset(x(117f), y(94f)), Offset(x(203f), y(94f)), from = y(34f), fromEnd = y(68f))
}

/** Dimension line with arrows and thin lines up to the measured points. */
private fun DrawScope.measure(ink: DrawingInk, a: Offset, b: Offset, from: Float, fromEnd: Float = from) {
    val thin = 1.dp.toPx()
    val thick = 2.5.dp.toPx()
    drawLine(ink.mark, Offset(a.x, from), Offset(a.x, a.y + 6.dp.toPx()), thin)
    drawLine(ink.mark, Offset(b.x, fromEnd), Offset(b.x, b.y + 6.dp.toPx()), thin)
    drawLine(ink.mark, a, b, thick, StrokeCap.Round)
    val head = 5.dp.toPx() * if (b.x >= a.x) 1 else -1
    for ((p, d) in listOf(a to head, b to -head)) {
        drawLine(ink.mark, p, Offset(p.x + d, p.y - 4.dp.toPx()), thick, StrokeCap.Round)
        drawLine(ink.mark, p, Offset(p.x + d, p.y + 4.dp.toPx()), thick, StrokeCap.Round)
    }
}

/** Colours of the own car, in the order of the 3D view (core/src/view/look.hpp). */
val PAINTS = listOf(0xFFC9CED6, 0xFFF3F4F5, 0xFF0C0E11, 0xFF4A5059, 0xFF123A78, 0xFF5F8AAB, 0xFF9C1218, 0xFF12402F, 0xFF8F4322, 0xFFB5A27F).map { Color(it) }

@Composable
fun PaintChoice(chosen: Int, onChoose: (Int) -> Unit, modifier: Modifier = Modifier) {
    val names = stringArrayResource(R.array.paint_names)
    val p = Miles.colors
    FlowRow(modifier.selectableGroup(), Arrangement.spacedBy(Space.s), Arrangement.spacedBy(Space.s)) {
        PAINTS.forEachIndexed { i, c ->
            Box(
                Modifier.size(56.dp).selectable(i == chosen, role = Role.RadioButton) { onChoose(i) }.semantics { contentDescription = names[i] }
                    .border(if (i == chosen) 3.dp else 0.dp, if (i == chosen) p.accentInk else Color.Transparent, CircleShape).padding(6.dp)
                    .clip(CircleShape).background(c).border(1.dp, p.outline, CircleShape), Alignment.Center,
            ) { if (i == chosen) Icon(Icons.check, null, Modifier.size(20.dp), tint = if (c.luminance() > 0.35f) Color.Black else Color.White) }
        }
    }
}

/** The way [back] from a page with entries. What is not saved yet is not thrown away without a question. */
@Composable
internal fun guarded(changed: () -> Boolean, back: () -> Unit): () -> Unit {
    var asking by rememberSaveable { mutableStateOf(false) }
    val leave = { if (changed()) asking = true else back() }
    BackHandler(onBack = leave)
    if (asking) Confirm(stringResource(R.string.discard_title), stringResource(R.string.discard_text), stringResource(R.string.discard), { asking = false; back() }, { asking = false })
    return leave
}
