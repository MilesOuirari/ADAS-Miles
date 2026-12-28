package com.adasmiles.ui.settings

import android.content.ClipData
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.ClipEntry
import androidx.compose.ui.platform.LocalClipboard
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.ChipTest
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.NetworkAtWork
import com.adasmiles.contracts.PhoneChips
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** What the networks do at the moment, asked twice per second. */
@Composable
internal fun atWork(chips: PhoneChips): List<NetworkAtWork> {
    val now by produceState(emptyList<NetworkAtWork>(), chips) { while (true) { value = chips.atWork(); delay(500) } }
    return now
}

@Composable
internal fun networkLine(n: NetworkAtWork, f: Format) =
    stringResource(R.string.chips_line, n.name, n.chip, f.number(n.milliseconds.toDouble(), 1), f.number(n.perSecond.toDouble()))

/** Which chip of the phone sees for the driver, and a measurement whose result can be sent to us. */
@Composable
fun ChipsScreen(deps: UiDeps, back: () -> Unit) = Page(stringResource(R.string.chips), back) {
    val chips = deps.chips ?: return@Page
    val test by chips.test.collectAsStateWithLifecycle()
    val drive by deps.drive.state.collectAsStateWithLifecycle()
    val networks = atWork(chips)
    val clipboard = LocalClipboard.current
    val scope = rememberCoroutineScope()
    val f = format

    Text(stringResource(R.string.chips_text))
    Section(stringResource(R.string.chips_now))
    if (networks.isEmpty()) Hint(stringResource(R.string.chips_idle), Modifier.padding(top = Space.s))
    for (n in networks) Text(networkLine(n, f), Modifier.padding(top = Space.s))

    Section(stringResource(R.string.chips_measure))
    Hint(stringResource(R.string.chips_measure_text), Modifier.padding(vertical = Space.s))
    when (val t = test) {
        is ChipTest.Running -> {
            // Android stops the measurement when the display goes off.
            DisposableEffect(Unit) { deps.system.keepScreenOn(true); onDispose { deps.system.keepScreenOn(false) } }
            Column(Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.chips_running, t.network.ifEmpty { stringResource(R.string.chips_all) }))
                LinearProgressIndicator({ t.share }, Modifier.fillMaxWidth().padding(vertical = Space.m), color = Miles.colors.accent, trackColor = Miles.colors.panelHigh)
            }
            Button(stringResource(R.string.cancel), chips::stop, Modifier.fillMaxWidth(), ButtonKind.PLAIN)
        }
        else -> {
            Button(stringResource(R.string.chips_measure), chips::measure, Modifier.fillMaxWidth(), enabled = drive.phase == DrivePhase.IDLE)
            if (t is ChipTest.Done) {
                Section(stringResource(R.string.chips_result))
                Button(stringResource(R.string.chips_copy), { scope.launch { clipboard.setClipEntry(ClipEntry(ClipData.newPlainText(null, t.report))) } }, Modifier.fillMaxWidth().padding(top = Space.s), ButtonKind.PLAIN)
                Button(stringResource(R.string.share), { deps.system.shareText("chips.txt", "text/plain", t.report) }, Modifier.fillMaxWidth().padding(top = Space.s), ButtonKind.PLAIN, Icons.share)
                Gap(Space.m)
                SelectionContainer { Text(t.report, style = Type.small) }
            }
        }
    }
}
