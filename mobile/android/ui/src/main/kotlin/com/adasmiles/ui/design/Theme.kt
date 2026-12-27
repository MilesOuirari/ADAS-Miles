package com.adasmiles.ui.design

import android.provider.Settings
import androidx.compose.animation.core.CubicBezierEasing
import androidx.compose.animation.core.FiniteAnimationSpec
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.ScrollableState
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.ReadOnlyComposable
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp

private val LocalPalette = staticCompositionLocalOf { Palette.Night }
private val LocalStill = staticCompositionLocalOf { false }

/** Colours and motion of the present look. */
object Miles {
    val colors: Palette @Composable @ReadOnlyComposable get() = LocalPalette.current
    /** The user has switched animations off: nothing may pulse or move by itself. */
    val still: Boolean @Composable @ReadOnlyComposable get() = LocalStill.current
}

/** Distances. Everything is a multiple of 4. */
object Space {
    val hair = 1.dp
    val xs = 4.dp
    val s = 8.dp
    val m = 12.dp
    val l = 16.dp
    /** Edge of a page. */
    val page = 20.dp
    val xl = 28.dp
    val xxl = 44.dp
    /** Smallest thing to touch, and the same while driving. */
    val touch = 48.dp
    val driveTouch = 72.dp
    /** Text lines longer than this are tiring to read. */
    val column = 620.dp
}

object Shapes {
    val control = RoundedCornerShape(14.dp)
    val panel = RoundedCornerShape(20.dp)
    val tag = RoundedCornerShape(8.dp)
}

object Motion {
    private val settle = CubicBezierEasing(0.2f, 0f, 0f, 1f)

    /** An answer to a touch. */
    @Composable fun <T> quick(): FiniteAnimationSpec<T> = if (Miles.still) snap() else tween(180, easing = settle)
    /** Something larger moves to a new place. */
    @Composable fun <T> calm(): FiniteAnimationSpec<T> = if (Miles.still) snap() else tween(420, easing = settle)
}

@Composable
fun MilesTheme(night: Boolean, content: @Composable () -> Unit) {
    val p = if (night) Palette.Night else Palette.Day
    val resolver = LocalContext.current.contentResolver
    val still = remember(resolver) { Settings.Global.getFloat(resolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) == 0f }
    // The few Material components in use (fields, sliders, dialogs) take their colours from here.
    val scheme = (if (night) darkColorScheme() else lightColorScheme()).copy(
        primary = p.accentInk, onPrimary = p.skyTop, primaryContainer = p.accent, onPrimaryContainer = p.onAccent,
        secondaryContainer = p.panelHigh, onSecondaryContainer = p.ink,
        background = p.skyLow, onBackground = p.ink, surface = p.panel, onSurface = p.ink,
        surfaceVariant = p.panelHigh, onSurfaceVariant = p.quiet, outline = p.outline, outlineVariant = p.line,
        surfaceContainer = p.panel, surfaceContainerHigh = p.panel, surfaceContainerHighest = p.panelHigh, surfaceContainerLow = p.panel,
        error = p.alarmInk, onError = p.skyTop,
    )
    val type = Typography().run {
        copy(
            headlineLarge = Type.title, headlineMedium = Type.title, headlineSmall = Type.heading, titleLarge = Type.heading, titleMedium = Type.strong,
            titleSmall = Type.small, bodyLarge = Type.body, bodyMedium = Type.small, bodySmall = Type.small,
            labelLarge = Type.strong, labelMedium = Type.small, labelSmall = Type.tiny,
        )
    }
    MaterialTheme(scheme, typography = type) {
        CompositionLocalProvider(
            LocalPalette provides p, LocalStill provides still, LocalContentColor provides p.ink, LocalTextStyle provides Type.body, content = content,
        )
    }
}

/** The ground of every page. */
@Composable
fun Modifier.sky(): Modifier = background(Miles.colors.skyBrush)

private val Palette.skyBrush get() = Brush.verticalGradient(listOf(skyTop, skyLow))

/**
 * Lets a 3D picture end softly in the ground of the page: at its foot, which lies at the share [foot] of the page
 * height, or without [foot] at its end side, when the picture is as high as the page.
 */
@Composable
fun BoxScope.IntoSky(foot: Float? = null) {
    val p = Miles.colors
    if (foot != null) {
        val ground = lerp(p.skyTop, p.skyLow, foot)
        Spacer(Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(72.dp).background(Brush.verticalGradient(listOf(ground.copy(alpha = 0f), ground))))
    } else {
        val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
        Spacer(Modifier.align(Alignment.CenterEnd).fillMaxHeight().width(120.dp).graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }.drawBehind {
            drawRect(p.skyBrush)
            val fade = listOf(Color.Transparent, Color.Black)
            drawRect(Brush.horizontalGradient(if (rtl) fade.reversed() else fade), blendMode = BlendMode.DstIn)
        })
    }
}

/** Text fades out where the page goes on, instead of being cut off by the bar or button next to it. */
fun Modifier.softEdges(scroll: ScrollableState, vertical: Boolean = true) = graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }.drawWithContent {
    drawContent()
    val depth = 28.dp.toPx()
    val rtl = !vertical && layoutDirection == LayoutDirection.Rtl
    val length = if (vertical) size.height else size.width
    fun fade(atStart: Boolean) {
        val from = if (atStart) 0f else length - depth
        val colors = if (atStart) listOf(Color.Transparent, Color.Black) else listOf(Color.Black, Color.Transparent)
        if (vertical) drawRect(Brush.verticalGradient(colors, from, from + depth), Offset(0f, from), Size(size.width, depth), blendMode = BlendMode.DstIn)
        else drawRect(Brush.horizontalGradient(colors, from, from + depth), Offset(from, 0f), Size(depth, size.height), blendMode = BlendMode.DstIn)
    }
    if (scroll.canScrollBackward) fade(atStart = !rtl)
    if (scroll.canScrollForward) fade(atStart = rtl)
}
