package com.adasmiles.ui.design

import androidx.compose.runtime.Immutable
import androidx.compose.ui.graphics.Color

/**
 * Colours by task. The ground is the sky of the 3D view, so every screen seems to stand in the same place.
 * Blue is the only accent; amber and red are reserved for warnings and for things that cannot be undone.
 * Every ink reaches 4.5:1 on every surface, [ink] and [quiet] 7:1 because the drive screen uses them.
 */
@Immutable
data class Palette(
    val night: Boolean,
    val skyTop: Color, val skyLow: Color,
    /** Raised areas, and areas raised above those. */
    val panel: Color, val panelHigh: Color,
    /** Hairlines, and outlines of things that can be touched (3:1). */
    val line: Color, val outline: Color,
    val ink: Color, val quiet: Color, val faint: Color,
    /** Filled accent, text on it, and accent used as text or drawing. */
    val accent: Color, val onAccent: Color, val accentInk: Color,
    val caution: Color, val onCaution: Color, val cautionInk: Color,
    val alarm: Color, val onAlarm: Color, val alarmInk: Color, val alarmGlow: Color,
    /** From low to high on the route and in diagrams: one hue, only the lightness changes. */
    val ramp: List<Color>,
) {
    /** What the drive screen puts behind text on top of the 3D view. */
    val scrim get() = skyTop

    companion object {
        val Night = Palette(
            night = true,
            skyTop = Color(0xFF06080C), skyLow = Color(0xFF131A24),
            panel = Color(0xFF18212C), panelHigh = Color(0xFF222D3A),
            line = Color(0xFF2B3644), outline = Color(0xFF6B7889),
            ink = Color(0xFFF2F6FB), quiet = Color(0xFFB4C0CF), faint = Color(0xFF93A0B2),
            accent = Color(0xFF1F6BEB), onAccent = Color.White, accentInk = Color(0xFF86B7FF),
            caution = Color(0xFFFFB020), onCaution = Color(0xFF1A1000), cautionInk = Color(0xFFFFC04D),
            alarm = Color(0xFFA8120B), onAlarm = Color.White, alarmInk = Color(0xFFFF8A80), alarmGlow = Color(0xFFFF3B30),
            ramp = listOf(Color(0xFF2E5CA6), Color(0xFF3F7DDB), Color(0xFF6BA4FF), Color(0xFFA6C9FF), Color(0xFFE6F0FF)),
        )
        val Day = Palette(
            night = false,
            skyTop = Color(0xFFDCE3EB), skyLow = Color(0xFFEEF2F6),
            panel = Color(0xFFFFFFFF), panelHigh = Color(0xFFF1F4F8),
            line = Color(0xFFC3CDD8), outline = Color(0xFF6E7C8C),
            ink = Color(0xFF0C141D), quiet = Color(0xFF364250), faint = Color(0xFF505D6E),
            accent = Color(0xFF1A5CD0), onAccent = Color.White, accentInk = Color(0xFF1454BE),
            caution = Color(0xFFFFB020), onCaution = Color(0xFF1A1000), cautionInk = Color(0xFF744600),
            alarm = Color(0xFFA8120B), onAlarm = Color.White, alarmInk = Color(0xFFAB170E), alarmGlow = Color(0xFFE0291F),
            ramp = listOf(Color(0xFF7FA9E8), Color(0xFF4A85DE), Color(0xFF1F62CC), Color(0xFF134596), Color(0xFF0A2A60)),
        )
    }
}

/** Traffic signs look the same by day and by night. */
object SignColors {
    val red = Color(0xFFD0201C)
    val white = Color(0xFFFFFFFF)
    val black = Color(0xFF101214)
}
