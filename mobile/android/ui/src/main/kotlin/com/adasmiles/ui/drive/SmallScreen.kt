package com.adasmiles.ui.drive

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.adasmiles.ui.Covered
import com.adasmiles.ui.design.Miles

/** The small window above another app, for example above the map: speed, limit, 3D view, and the colour of an alert. */
@Composable
fun SmallScreen(ui: DriveUi, picture: @Composable (Covered, Modifier) -> Unit) =
    CompositionLocalProvider(LocalDensity provides Density(LocalDensity.current.density, 1f)) {
        BoxWithConstraints(Modifier.fillMaxSize().background(Miles.colors.skyLow)) {
            val p = Miles.colors
            // The system scales the window freely; everything follows its height.
            val u = minOf(maxHeight.value / 135, maxWidth.value / 240)
            picture(Covered(bottom = 0.10f, left = 0.18f), Modifier.fillMaxSize())
            Box(Modifier.fillMaxSize().background(Brush.verticalGradient(0f to p.scrim.copy(alpha = 0.78f), 0.62f to p.scrim.copy(alpha = 0f))))
            Row(Modifier.fillMaxWidth().padding(horizontal = (14 * u).dp, vertical = (14 * u).dp), Arrangement.SpaceBetween, Alignment.Top) {
                Speed(ui, (58 * u).sp)
                if (ui.sign != null) Sign(ui.sign, (46 * u).dp)
            }
            val alert: Pair<Color, Color>? = when (ui.message) {
                is Message.Critical -> p.alarmGlow to p.onAlarm
                is Message.Caution -> p.caution to p.onCaution
                is Message.Trouble -> Color.Transparent to p.onCaution
                else -> null
            }
            if (alert != null) {
                val strong = ui.message is Message.Critical
                val w = ui.message!!.words
                if (alert.first != Color.Transparent) Box(Modifier.fillMaxSize().border(((if (strong) 11 else 7) * u).dp, alert.first))
                Box(
                    Modifier.align(Alignment.BottomStart).padding((14 * u).dp).size(((if (strong) 60 else 42) * u).dp)
                        .background(if (strong) p.alarm else p.caution, CircleShape), contentAlignment = Alignment.Center,
                ) { Icon(w.icon, stringResource(w.title), Modifier.size(((if (strong) 46 else 32) * u).dp), tint = alert.second) }
            }
        }
    }
