package com.adasmiles.ui.offroad

import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import com.adasmiles.contracts.Settings
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.SwitchRow
import com.adasmiles.ui.format
import com.adasmiles.ui.settings.Named
import kotlinx.coroutines.launch
import kotlin.math.abs

/** The off-road part of the settings. Both limits belong to the driver: the app has no idea when a car tips over. */
@Composable
internal fun OffRoadSection(s: Settings, change: ((Settings) -> Settings) -> Unit, go: (String) -> Unit) {
    val f = format
    Section(stringResource(R.string.offroad))
    val about = stringResource(R.string.set_offroad_text) + if (s.cameraOnly) " " + stringResource(R.string.set_offroad_camera) else ""
    SwitchRow(stringResource(R.string.set_offroad), s.offRoad, { on -> if (on && !s.offRoadNoticeSeen) go(Routes.OFF_ROAD) else change { it.withOffRoad(on) } }, detail = about)
    if (s.offRoad) {
        val limits = @Composable { name: Int, now: Int, set: Settings.(Int) -> Settings ->
            Named(stringResource(name)) { Choice(LIMITS, LIMITS.minBy { abs(it - now) }, { f.degrees(it.toDouble()) }, { v -> change { it.set(v) } }) }
        }
        limits(R.string.set_tilt_side, s.tiltSideLimit) { copy(tiltSideLimit = it) }
        limits(R.string.set_tilt_nose, s.tiltNoseLimit) { copy(tiltNoseLimit = it) }
        Hint(stringResource(R.string.set_tilt_text), Modifier.padding(bottom = Space.s))
    }
    ListRow(stringResource(R.string.recordings), icon = Icons.record, onClick = { go(Routes.RECORDINGS) }, last = true, trailing = { Icon(Icons.next, null, tint = Miles.colors.faint) })
}

/** Offered are steps that one can tell apart in the seat. */
private val LIMITS = listOf(15, 20, 25, 30, 35, 40)

/** The notice as a page of its own, when the switch in the settings was touched. */
@Composable
fun OffRoadNoticeScreen(deps: UiDeps, back: () -> Unit) {
    val scope = rememberCoroutineScope()
    OffRoadNotice({ scope.launch { deps.settings.update { it.offRoadAccepted() }; back() } }, back)
}
