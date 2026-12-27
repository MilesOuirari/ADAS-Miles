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
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.SeenRoadUser
import com.adasmiles.ui.Covered
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format

/**
 * What the camera sees, with a thin box around everything that was recognised. For checking the holder: the road
 * must be in the middle and nothing in front of the lens. Not made for driving with it.
 */
@Composable
fun CameraScreen(seen: List<SeenRoadUser>, shape: Float?, picture: @Composable (Modifier) -> Unit, covered: Covered, modifier: Modifier = Modifier) =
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
                Boxes(seen)
            }
        }
    }

@Composable
private fun Boxes(seen: List<SeenRoadUser>) {
    val measurer = rememberTextMeasurer()
    val format: Format = format
    val near = Color(0xFF6FD0FF)
    val far = Color(0xCCFFFFFF)
    val style: TextStyle = Type.drive(16.sp).copy(color = Color.White)
    val back = Miles.colors.skyTop.copy(alpha = 0.75f)
    Canvas(Modifier.fillMaxSize()) {
        for (o in seen) {
            val box = boxOf(o, size) ?: continue
            drawRect(if (o.inPath) near else far, box.topLeft, box.size, style = Stroke((if (o.inPath) 2.5.dp else 1.5.dp).toPx()))
            // Only what is really measured gets a number.
            if (!o.reliable) continue
            val text = measurer.measure(format.gap(o.ahead.toDouble()).toString(), style, maxLines = 1)
            val at = Offset(box.left.coerceAtMost(size.width - text.size.width - 8.dp.toPx()).coerceAtLeast(0f), (box.top - text.size.height - 4.dp.toPx()).coerceAtLeast(0f))
            drawRect(back, at, Size(text.size.width + 8.dp.toPx(), text.size.height.toFloat()))
            drawText(text, topLeft = at + Offset(4.dp.toPx(), 0f))
        }
    }
}

/** Null if the box is damaged or outside of the picture. */
internal fun boxOf(o: SeenRoadUser, size: Size): Rect? {
    if (!(o.left.isFinite() && o.top.isFinite() && o.rightEdge.isFinite() && o.bottom.isFinite())) return null
    val r = Rect(o.left.coerceIn(0f, 1f) * size.width, o.top.coerceIn(0f, 1f) * size.height, o.rightEdge.coerceIn(0f, 1f) * size.width, o.bottom.coerceIn(0f, 1f) * size.height)
    return r.takeIf { it.width >= 1 && it.height >= 1 }
}

/** Learning again after the holder was moved, and on request the numbers behind the picture. */
@Composable
internal fun CameraTools(r: Reading?, numbers: Boolean, onRecalibrate: () -> Unit, s: DriveScale) {
    val again = @Composable { DriveButton(Icons.camera, stringResource(R.string.camera_learn_again), onRecalibrate, s) }
    if (!numbers || r == null) again() else Row(
        Modifier.clip(RoundedCornerShape(s.dp(18))).background(Miles.colors.panel.copy(alpha = 0.94f)).padding(start = s.dp(16)), Arrangement.spacedBy(s.dp(12)), Alignment.CenterVertically,
    ) {
        val f = format
        fun degrees(x: Float) = f.number(Math.toDegrees(x.toDouble()), 1) + "°"
        val style = Type.drive(15.sp, strong = false)
        Column(Modifier.weight(1f).padding(vertical = s.dp(8))) {
            Text(stringResource(R.string.diagnosis_speed, f.number(r.fps.toDouble(), 1), f.number(r.latencyMs.toDouble()), r.tier), style = style)
            Text(stringResource(R.string.diagnosis_pose, degrees(r.posePitch), degrees(r.poseYaw), degrees(r.poseRoll), f.number(r.poseHeight.toDouble(), 2)), style = style)
        }
        again()
    }
}
