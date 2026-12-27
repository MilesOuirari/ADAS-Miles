package com.adasmiles.ui.link

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.LifecycleStartEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.SharedMoment
import com.adasmiles.ui.Format
import com.adasmiles.ui.LocalFormat
import com.adasmiles.ui.R
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.drive.DriveUi
import com.adasmiles.ui.drive.DriveUiMaker
import com.adasmiles.ui.drive.Glass
import com.adasmiles.ui.drive.HeadUpScreen
import com.adasmiles.ui.rememberFormat
import kotlinx.coroutines.delay

/** The head-up display with what the phone in the holder sees. It looks for that phone as long as it is on the screen. */
@Composable
fun ReceiverScreen(deps: UiDeps, back: () -> Unit) {
    val link = deps.secondPhone ?: return
    val settings by deps.settings.settings.collectAsStateWithLifecycle()
    // Without regard to the life cycle: after a pause it would begin with the state from before.
    val state by link.receiving.collectAsState()
    val bluetooth by link.bluetooth.collectAsState()
    LifecycleStartEffect(settings.holderPhone) {
        link.connect(settings.holderPhone)
        onStopOrDispose { link.disconnect() }
    }
    DisposableEffect(settings.headUpBrightness) {
        deps.system.setBrightness(settings.headUpBrightness)
        onDispose { deps.system.setBrightness(null) }
    }
    val connected = state is Receiving.Connected
    // Forgotten in a parked car, it must not empty the battery.
    LaunchedEffect(connected) { deps.system.keepScreenOn(true); if (!connected) { delay(PATIENCE_MS); deps.system.keepScreenOn(false) } }
    DisposableEffect(Unit) { onDispose { deps.system.keepScreenOn(false) } }

    val maker = remember { DriveUiMaker() }
    when (val s = state) {
        is Receiving.Connected -> {
            val format = rememberFormat(settings.copy(miles = s.moment.miles))
            CompositionLocalProvider(LocalFormat provides format) {
                HeadUpScreen(remember(s.moment, format) { maker.make(s.moment, settings, format) }, settings.headUpFlipped, back, watching = true)
            }
        }
        // The driver looks for it in the windscreen, all others are read on the phone itself.
        Receiving.Lost -> Words(Icons.bluetooth, stringResource(R.string.link_lost), null, settings.headUpFlipped, back)
        Receiving.Ended -> Words(Icons.check, stringResource(R.string.link_ended), stringResource(R.string.link_ended_text), false, back)
        is Receiving.WrongVersion -> Words(
            Icons.warning, stringResource(R.string.link_version), if (s.other.isBlank()) null else stringResource(R.string.link_version_text, s.other), false, back,
        )
        Receiving.Idle, Receiving.Connecting ->
            if (bluetooth) Words(Icons.bluetooth, stringResource(R.string.link_connecting), stringResource(R.string.link_connecting_text), false, back)
            else Words(Icons.bluetooth, stringResource(R.string.link_off), null, false, back)
    }
}

/** The same rules as in the phone in the holder decide what is shown, also when something is too fast. */
internal fun DriveUiMaker.make(m: SharedMoment, own: Settings, format: Format): DriveUi {
    val reading = Reading(
        0.0, demo = m.demo, speed = m.speed, limit = m.limit, sight = m.sight, sightReason = m.sightReason, alert = m.alert,
        leadDistance = m.headway?.let { h -> m.speed?.let { it * h } }, leadReliable = m.leadReliable, headway = m.headway, calibrated = m.calibrated,
    )
    val state = DriveState(if (m.demo) DrivePhase.DEMO else DrivePhase.DRIVING, reading, problems = m.problems, restAfterS = if (m.rest) 0.0 else null, waiting = m.waiting)
    // Whether the other phone has Pro was checked there.
    return make(state, own.copy(speedMarginKmh = m.speedMarginKmh), ProStatus(ProKind.SUBSCRIBED), CarProfile(), format)
}

@Composable
private fun Words(icon: ImageVector, title: String, detail: String?, flipped: Boolean, onExit: () -> Unit) = Glass(flipped, onExit) { wide, u ->
    val lost = detail == null
    // What is read on the phone itself follows the font setting, as far as there is room.
    val s = u * if (lost) 1f else LocalConfiguration.current.fontScale.coerceIn(1f, 1.5f)
    Column(Modifier.semantics(mergeDescendants = true) { liveRegion = LiveRegionMode.Polite }, Arrangement.spacedBy((16 * u).dp), Alignment.CenterHorizontally) {
        Icon(icon, null, Modifier.size(((if (lost) 110 else 64) * u).dp), tint = if (lost) Miles.colors.caution else LIGHT)
        Text(title, style = Type.drive(((if (lost) 44 else 30) * s).coerceAtLeast(24f).sp), color = if (lost) Miles.colors.caution else Color.White, textAlign = TextAlign.Center)
        if (detail != null) Text(
            detail, Modifier.widthIn(max = ((if (wide) 560 else 340) * s).dp), style = Type.drive((22 * s).coerceAtLeast(18f).sp, strong = false), color = LIGHT, textAlign = TextAlign.Center,
        )
    }
}

private val LIGHT = Color(0xFFD5DCE6)
private const val PATIENCE_MS = 600_000L
