package com.adasmiles.ui.offroad

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.adasmiles.contracts.GroundKind
import com.adasmiles.contracts.GroundPicture
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Palette
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.drive.DriveScale

/** How a cell is drawn. The names of the dangerous ones stand below the picture, and the most dangerous first: where room is short, the last one goes. */
internal enum class GroundMark(val word: Int? = null) {
    HARD(R.string.ground_hard), SOFT(R.string.ground_soft), STEEP(R.string.ground_steep), HIDDEN(R.string.ground_hidden), PLANTS(R.string.ground_plants), SLOW, EASY,
}

/** What matters most about a cell; null = never seen, and that must not look like free ground. */
internal fun GroundPicture.markAt(i: Int, steepFrom: Int): GroundMark? {
    if (hidden[i].toInt() != 0) return GroundMark.HIDDEN
    val slope = steep[i].toInt() and 0xFF
    val tooSteep = slope != NOT_KNOWN && slope >= steepFrom
    return when (GroundKind.entries.getOrNull(kind[i].toInt() and 0xFF)) {
        GroundKind.HARD -> GroundMark.HARD
        GroundKind.SOFT -> GroundMark.SOFT
        GroundKind.EASY -> if (tooSteep) GroundMark.STEEP else GroundMark.EASY
        GroundKind.SLOW -> if (tooSteep) GroundMark.STEEP else GroundMark.SLOW
        GroundKind.PLANTS -> if (tooSteep) GroundMark.STEEP else GroundMark.PLANTS
        GroundKind.SKY, null -> if (tooSteep) GroundMark.STEEP else null
    }
}

/** All marks row by row; empty if the picture is damaged. */
internal fun GroundPicture.marks(steepFrom: Int): List<GroundMark?> {
    val n = columns * rows
    return if (n <= 0 || kind.size < n || steep.size < n || hidden.size < n) emptyList() else List(n) { markAt(it, steepFrom) }
}

/** The ground ahead from above, the own car at the lower edge. It is no permission to drive: what was never seen stays empty. */
@Composable
fun GroundTile(ground: GroundPicture?, steepFrom: Int, s: DriveScale, modifier: Modifier = Modifier) {
    val marks = remember(ground, steepFrom) { ground?.marks(steepFrom) ?: emptyList() }
    val named = remember(marks) { GroundMark.entries.filter { m -> m.word != null && marks.count { it == m } >= WORTH_A_WORD } }
    val about = stringResource(R.string.ground_spoken)
    val spoken = listOf(about).plus(named.map { stringResource(it.word!!) }).joinToString(", ")
    BoxWithConstraints(modifier.clearAndSetSemantics { contentDescription = spoken }, Alignment.Center) {
        val columns = ground?.columns?.takeIf { marks.isNotEmpty() } ?: 40
        val rows = ground?.rows?.takeIf { marks.isNotEmpty() } ?: 50
        val picture = Modifier.aspectRatio(columns.toFloat() / rows, matchHeightConstraintsFirst = true)
        // Four dangers need three lines in the narrowest tile.
        val lines = ((maxHeight - s.dp(110)) / s.dp(26)).toInt().coerceIn(1, 5)
        Column(Modifier.fillMaxSize(), Arrangement.spacedBy(s.dp(6), Alignment.CenterVertically), Alignment.CenterHorizontally) {
            GroundMap(marks, columns, rows, s, Modifier.weight(1f, fill = false).then(picture))
            FlowRow(horizontalArrangement = Arrangement.spacedBy(s.dp(10)), verticalArrangement = Arrangement.spacedBy(s.dp(4)), maxLines = lines) { for (m in named) Entry(m, s) }
        }
    }
}

@Composable
private fun Entry(m: GroundMark, s: DriveScale) = Row(horizontalArrangement = Arrangement.spacedBy(s.dp(6)), verticalAlignment = Alignment.CenterVertically) {
    val p = Miles.colors
    Canvas(Modifier.size(s.dp(20))) { fill(m, Path().apply { addRect(Rect(Offset.Zero, size)) }, p, s.dp(1).toPx()) }
    Text(stringResource(m.word!!), style = Type.drive((17 * s.u).coerceAtLeast(16f).sp, strong = false), color = p.ink, maxLines = 1, softWrap = false)
}

@Composable
private fun GroundMap(marks: List<GroundMark?>, columns: Int, rows: Int, s: DriveScale, modifier: Modifier) {
    val p = Miles.colors
    Canvas(modifier) {
        val w = size.width / columns
        val h = size.height / rows
        drawRect(p.line, style = Stroke(1.dp.toPx()))
        for (m in GroundMark.entries.reversed()) {
            val area = Path()
            for (row in 0 until rows) {
                var from = -1
                for (column in 0..columns) {
                    val ours = column < columns && marks.getOrNull(row * columns + column) == m
                    if (ours && from < 0) from = column
                    // The first row lies at the car, which stands at the lower edge.
                    if (!ours && from >= 0) { area.addRect(Rect(from * w, size.height - (row + 1) * h - 0.5f, column * w, size.height - row * h)); from = -1 }
                }
            }
            if (!area.isEmpty) fill(m, area, p, s.dp(1).toPx())
        }
        // Own car
        val a = s.dp(13).toPx()
        val c = Offset(size.width / 2, size.height - a * 1.2f)
        val shape = Path().apply { moveTo(c.x, c.y - a * 1.15f); lineTo(c.x + a * 0.85f, c.y + a); lineTo(c.x, c.y + a * 0.55f); lineTo(c.x - a * 0.85f, c.y + a); close() }
        drawPath(shape, p.skyTop, style = Stroke(s.dp(8).toPx(), join = StrokeJoin.Round))
        drawPath(shape, p.ink)
    }
}

/** Colour and pattern of a mark. Each has its own pattern, so nobody needs to tell the colours apart. [u]: one dp of the drive screen. */
private fun DrawScope.fill(m: GroundMark, area: Path, p: Palette, u: Float) {
    val box = area.getBounds()
    val dark = p.onCaution
    drawPath(
        area,
        when (m) {
            GroundMark.EASY -> p.accentInk.copy(alpha = 0.75f)
            GroundMark.SLOW -> p.accentInk.copy(alpha = 0.32f)
            GroundMark.PLANTS -> p.panelHigh
            GroundMark.SOFT, GroundMark.STEEP -> p.caution
            GroundMark.HARD -> p.ink
            GroundMark.HIDDEN -> p.panel
        },
    )
    clipPath(area) {
        when (m) {
            GroundMark.EASY, GroundMark.HARD -> Unit
            GroundMark.SLOW -> spots(box, 9 * u) { drawCircle(p.accentInk, 1.3f * u, it) }
            GroundMark.PLANTS -> spots(box, 15 * u) { for (d in intArrayOf(-1, 1)) drawLine(p.outline, it, it + Offset(d * 3f * u, -4.5f * u), 1.5f * u, StrokeCap.Round) }
            GroundMark.SOFT -> rows(box, 8 * u) { y ->
                val wave = Path().apply { moveTo(box.left, y); var x = box.left; while (x < box.right) { quadraticTo(x + 2.5f * u, y - 4 * u, x + 5 * u, y); quadraticTo(x + 7.5f * u, y + 4 * u, x + 10 * u, y); x += 10 * u } }
                drawPath(wave, dark, style = Stroke(1.8f * u))
            }
            GroundMark.STEEP -> lines(box, 7 * u, 0f, dark, 2.4f * u)
            GroundMark.HIDDEN -> lines(box, 8 * u, box.height, p.quiet, 2f * u)
        }
    }
}

private inline fun rows(box: Rect, step: Float, draw: (Float) -> Unit) { var y = box.top + step / 2; while (y < box.bottom + step) { draw(y); y += step } }

private inline fun spots(box: Rect, step: Float, draw: (Offset) -> Unit) {
    var odd = false
    rows(box, step) { y -> var x = box.left + if (odd) step else step / 2; while (x < box.right) { draw(Offset(x, y)); x += step }; odd = !odd }
}

/** Parallel lines from top to bottom, [lean] further to the left at the foot. */
private fun DrawScope.lines(box: Rect, step: Float, lean: Float, color: Color, width: Float) {
    var x = box.left + step / 2
    while (x < box.right + lean) { drawLine(color, Offset(x, box.top), Offset(x - lean, box.bottom), width); x += step }
}

private const val NOT_KNOWN = 255
/** Fewer cells than these are mistakes of the camera rather than ground. */
private const val WORTH_A_WORD = 6
