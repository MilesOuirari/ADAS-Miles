package com.adasmiles.ui.offroad

import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.RoundRect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.PathOperation
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.digitBox
import com.adasmiles.ui.drive.DriveScale
import com.adasmiles.ui.format
import kotlin.math.cos
import kotlin.math.sin

/** From where one looks at the car. */
enum class TiltView { BEHIND, SIDE }

/**
 * One lean of the car: a picture that turns with it, and the number. At the driver's own limit the whole instrument
 * becomes a yellow sign with a word: form, colour and text say the same.
 */
@Composable
fun TiltDial(tilt: TiltUi, view: TiltView, s: DriveScale, modifier: Modifier = Modifier) {
    val p = Miles.colors
    val name = stringResource(if (view == TiltView.BEHIND) R.string.tilt_side else R.string.tilt_nose)
    val ink = if (tilt.over) p.onCaution else p.ink
    val spoken = spoken(tilt, view)
    val limit = "$name. ${stringResource(R.string.tilt_limit)}"
    BoxWithConstraints(
        modifier.clip(RoundedCornerShape(s.dp(22))).then(if (tilt.over) Modifier.background(p.caution) else Modifier)
            .semantics { contentDescription = spoken },
    ) {
        // Said once when the limit is reached, not again with every degree.
        if (tilt.over) Box(Modifier.size(1.dp).semantics { contentDescription = limit; liveRegion = LiveRegionMode.Assertive })
        val number = @Composable { v: Int ->
            val size = s.figure(v)
            Text(tilt.degrees?.let { format.degrees(it.toDouble()) } ?: UNKNOWN, Modifier.digitBox(size), style = Type.digits(size), color = if (tilt.degrees == null) p.faint else ink, maxLines = 1, softWrap = false)
        }
        val word = @Composable {
            Row(Modifier.padding(top = s.dp(7)), Arrangement.spacedBy(s.dp(5)), Alignment.CenterVertically) {
                if (tilt.over) Icon(Icons.warning, null, Modifier.size(s.dp(21)), tint = ink)
                Text(if (tilt.over) stringResource(R.string.tilt_limit) else name, style = Type.drive(s.text(21), strong = tilt.over), color = if (tilt.over) ink else p.quiet, maxLines = 1, softWrap = false)
            }
        }
        // A flat place has no room below the picture: there the number stands in the ground that the picture leaves empty.
        val flat = maxHeight < maxWidth * 0.8f + s.dp(80)
        Column(Modifier.fillMaxSize().padding(bottom = s.dp(8)).clearAndSetSemantics {}, horizontalAlignment = Alignment.CenterHorizontally) {
            Box(Modifier.weight(1f).fillMaxWidth(), Alignment.BottomCenter) {
                TiltPicture(tilt, view, Modifier.fillMaxSize(), foot = if (flat) DEEP else FOOT)
                if (flat) number(46)
            }
            if (!flat) number(54)
            word()
        }
    }
}

@Composable
internal fun spoken(t: TiltUi, view: TiltView): String {
    val n = t.degrees ?: return stringResource(if (view == TiltView.BEHIND) R.string.tilt_side_unknown else R.string.tilt_nose_unknown)
    val plus = (t.angle ?: 0f) >= 0
    val text = stringResource(
        when { view == TiltView.BEHIND && plus -> R.string.tilt_right; view == TiltView.BEHIND -> R.string.tilt_left; plus -> R.string.tilt_up; else -> R.string.tilt_down }, n,
    )
    return if (t.over) text + ". " + stringResource(R.string.tilt_limit) else text
}

/** The car on its slope between the marks of the limit. Without a value it stands level and pale. */
@Composable
fun TiltPicture(tilt: TiltUi, view: TiltView, modifier: Modifier = Modifier, foot: Float = FOOT) {
    val p = Miles.colors
    // Seen from the right the car looks to the right: nose up turns the picture against the clock.
    val turned = (tilt.angle ?: 0f).coerceIn(-80f, 80f) * if (view == TiltView.BEHIND) 1 else -1
    val angle by animateFloatAsState(turned, if (Miles.still) snap() else tween(140, easing = LinearEasing), label = "tilt")
    val known = tilt.angle != null
    val ink = if (tilt.over) p.onCaution else if (known) p.ink else p.outline
    val glass = if (tilt.over) p.caution else p.skyTop
    val mark = if (tilt.over) p.onCaution else p.cautionInk
    Canvas(modifier) {
        // The ground turns about its middle; above it stands the car, and beside both the marks.
        val r = minOf(size.width / 2f, size.height / (TOP + foot)) * 0.98f
        val c = Offset(size.width / 2, size.height / 2 + r * (TOP - foot) / 2)
        marks(c, r, tilt.limit.toFloat(), mark, if (tilt.over) ink else p.outline)
        rotate(angle, c) {
            val reach = r * 0.84f
            // The slope: full at its edge and fading below.
            drawArc(Brush.verticalGradient(listOf(ink.copy(alpha = if (tilt.over) 0.30f else 0.24f), ink.copy(alpha = 0f)), c.y, c.y + reach * 0.62f), 0f, 180f, true, Offset(c.x - reach, c.y - reach), Size(2 * reach, 2 * reach))
            drawLine(ink, Offset(c.x - reach, c.y), Offset(c.x + reach, c.y), r * 0.05f, StrokeCap.Round)
            val k = r * if (view == TiltView.BEHIND) 0.84f else 1.14f
            translate(c.x, c.y - r * 0.022f) { scale(k, Offset.Zero) { car(view, ink, glass) } }
        }
    }
}

/**
 * Left and right of the car: a small line for level ground, and from the limit on a band that the slope must not touch.
 * Both ends, because the car can lean to either side.
 */
private fun DrawScope.marks(c: Offset, r: Float, limit: Float, color: Color, quiet: Color) {
    val outer = r * 0.94f
    val box = Offset(c.x - outer, c.y - outer)
    val round = Size(2 * outer, 2 * outer)
    val band = Stroke(r * 0.10f)
    val end = maxOf(limit + 8f, 45f).coerceAtMost(60f)
    for (side in intArrayOf(0, 180)) for (way in intArrayOf(-1, 1)) {
        drawArc(quiet, side + way * 3f, way * (limit - 5f).coerceAtLeast(1f), false, box, round, style = Stroke(r * 0.022f))
        drawArc(color, side + way * limit, way * (end - limit), false, box, round, style = band)
        // The edge of the band reaches further in: that is the limit itself.
        val a = Math.toRadians((side + way * (limit + 1.3f)).toDouble())
        fun at(x: Float) = c + Offset((x * cos(a)).toFloat(), (x * sin(a)).toFloat())
        drawLine(color, at(r * 0.84f), at(r * 0.995f), r * 0.045f, StrokeCap.Butt)
    }
    for (side in intArrayOf(-1, 1)) drawLine(quiet, Offset(c.x + side * r * 0.90f, c.y), Offset(c.x + side * r * 0.98f, c.y), r * 0.03f)
}

/** Wheels on the line y = 0, height upwards negative, one unit long or wide. */
private fun DrawScope.car(view: TiltView, ink: Color, glass: Color) {
    val (body, windows, lights) = if (view == TiltView.BEHIND) rear else profile
    drawPath(body, ink)
    drawPath(windows, glass)
    drawPath(lights, glass)
}

private fun shape(build: Path.() -> Unit) = Path().apply(build)
private fun Path.box(left: Float, top: Float, right: Float, bottom: Float, r: Float) = addRoundRect(RoundRect(Rect(left, top, right, bottom), CornerRadius(r)))
private fun Path.ring(x: Float, y: Float, outer: Float, inner: Float) { addOval(Rect(Offset(x, y), outer)); addOval(Rect(Offset(x, y), inner)) }

/** An upright car from behind: body, rear window, and lights with the spare wheel. */
private val rear by lazy {
    Triple(
        shape {
            box(-0.47f, -0.26f, -0.27f, 0f, 0.05f); box(0.27f, -0.26f, 0.47f, 0f, 0.05f)
            box(-0.50f, -0.55f, 0.50f, -0.13f, 0.07f)
            moveTo(-0.45f, -0.52f); lineTo(-0.37f, -0.88f); quadraticTo(-0.35f, -0.94f, -0.28f, -0.94f); lineTo(0.28f, -0.94f); quadraticTo(0.35f, -0.94f, 0.37f, -0.88f); lineTo(0.45f, -0.52f); close()
            box(-0.30f, -0.985f, -0.24f, -0.92f, 0.01f); box(0.24f, -0.985f, 0.30f, -0.92f, 0.01f)
        },
        shape { moveTo(-0.345f, -0.58f); lineTo(-0.285f, -0.85f); lineTo(0.285f, -0.85f); lineTo(0.345f, -0.58f); close() },
        shape {
            fillType = PathFillType.EvenOdd
            box(-0.455f, -0.48f, -0.375f, -0.34f, 0.02f); box(0.375f, -0.48f, 0.455f, -0.34f, 0.02f)
            ring(0f, -0.38f, 0.165f, 0.135f)
            addOval(Rect(Offset(0f, -0.38f), 0.045f))
        },
    )
}

/** The same car from the right: body with wheels, windows, and the gaps around the wheels. */
private val profile by lazy {
    val wheels = floatArrayOf(-0.285f, 0.285f)
    val body = shape {
        moveTo(-0.48f, -0.115f); lineTo(-0.48f, -0.32f); lineTo(-0.455f, -0.505f); quadraticTo(-0.45f, -0.54f, -0.41f, -0.54f)
        lineTo(0.03f, -0.54f); quadraticTo(0.07f, -0.54f, 0.095f, -0.505f); lineTo(0.185f, -0.355f); lineTo(0.42f, -0.325f); quadraticTo(0.475f, -0.315f, 0.48f, -0.25f); lineTo(0.48f, -0.115f); close()
    }
    val arches = shape { for (x in wheels) addOval(Rect(Offset(x, -0.118f), 0.145f)) }
    Triple(
        shape {
            addPath(Path().apply { op(body, arches, PathOperation.Difference) })
            for (x in wheels) addOval(Rect(Offset(x, -0.118f), 0.118f))
            // Spare wheel
            box(-0.525f, -0.42f, -0.485f, -0.20f, 0.018f)
        },
        shape {
            moveTo(-0.425f, -0.36f); lineTo(-0.405f, -0.49f); lineTo(-0.215f, -0.49f); lineTo(-0.215f, -0.36f); close()
            moveTo(-0.185f, -0.36f); lineTo(-0.185f, -0.49f); lineTo(0.03f, -0.49f); lineTo(0.115f, -0.36f); close()
        },
        shape { for (x in wheels) addOval(Rect(Offset(x, -0.118f), 0.045f)) },
    )
}

/** Shares of the radius that the picture needs above and below the turning point. */
private const val TOP = 0.92f
private const val FOOT = 0.66f
private const val DEEP = 0.82f
/** Said in every place where a value is missing. */
internal const val UNKNOWN = "--"
