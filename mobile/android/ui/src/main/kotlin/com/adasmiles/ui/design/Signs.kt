package com.adasmiles.ui.design

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/**
 * Speed limit as on German roads (signs 274 and 282). The number is always the one on the road sign. [warn] makes
 * the sign grow and puts a red halo around it; the face stays white, because it must be readable just then.
 */
@Composable
fun LimitSign(kmh: Int?, size: Dp, label: String, modifier: Modifier = Modifier, wetOnly: Boolean = false, warn: Boolean = false, unit: String? = null) {
    val grown by animateFloatAsState(if (warn) 1f else 0f, Motion.quick(), label = "warn")
    val alarm = Miles.colors.alarmGlow
    Column(
        modifier.clearAndSetSemantics { contentDescription = label },
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(size * 0.07f),
    ) {
        Box(Modifier.size(size).graphicsLayer { scaleX = 1 + 0.06f * grown; scaleY = scaleX }, contentAlignment = Alignment.Center) {
            Canvas(Modifier.fillMaxSize()) {
                val r = this.size.minDimension / 2
                if (grown > 0) drawCircle(alarm.copy(alpha = 0.95f * grown), r * (1 + 0.115f * grown))
                if (grown > 0) drawCircle(SignColors.white, r * 1.02f)
                drawCircle(SignColors.white, r)
                if (kmh != null) drawCircle(SignColors.red, r * 0.865f, style = Stroke(r * 0.2f))
                else {
                    drawCircle(SignColors.black, r * 0.95f, style = Stroke(r * 0.035f))
                    val face = Path().apply { addOval(Rect(center, r * 0.93f)) }
                    clipPath(face) {
                        for (k in -2..2) {
                            val d = k * r * 0.15f
                            drawLine(SignColors.black, Offset(center.x - r + d, center.y + r + d), Offset(center.x + r + d, center.y - r + d), r * 0.062f)
                        }
                    }
                }
            }
            if (kmh != null) {
                val digits = with(LocalDensity.current) { (size * if (kmh >= 100) 0.40f else 0.52f).toSp() }
                Text(kmh.toString(), Modifier.digitBox(digits), color = SignColors.black, style = Type.digits(digits), maxLines = 1, softWrap = false)
            }
        }
        if (wetOnly) Box(
            Modifier.background(SignColors.white, RoundedCornerShape(3.dp)).border(1.5.dp, SignColors.black, RoundedCornerShape(3.dp))
                .padding(horizontal = size * 0.16f, vertical = size * 0.03f),
        ) { Icon(Icons.rain, null, Modifier.size(size * 0.32f), tint = SignColors.black) }
        if (unit != null) Text(unit, style = with(LocalDensity.current) { Type.drive((size * 0.21f).toSp()) }, color = Miles.colors.quiet)
    }
}
