package com.adasmiles.ui.link

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.SecondPhone
import com.adasmiles.contracts.Sending
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.PairedDevice
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.SwitchRow
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.drive.LyingPhone
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.pro.Locked
import com.adasmiles.ui.settings.SettingsViewModel
import kotlinx.coroutines.launch

/** What two phones can do together, and which of them this one is. */
@Composable
fun SecondPhoneScreen(deps: UiDeps, go: (String) -> Unit, back: () -> Unit) {
    val link = deps.secondPhone ?: return
    val model = milesModel { SettingsViewModel(deps) }
    Page(stringResource(R.string.link), back) {
        Idea(deps, link)
        Section(stringResource(R.string.link_holder))
        Send(deps, link, model) { go(Routes.PRO) }
        Section(stringResource(R.string.link_dashboard))
        Show(deps, model) { go(Routes.HEAD_UP) }
        Section(stringResource(R.string.link_pair))
        Pair(deps)
    }
}

/** The same during a drive, when this phone can only be the one in the holder. */
@Composable
fun SendScreen(deps: UiDeps, back: () -> Unit) {
    val link = deps.secondPhone ?: return
    val model = milesModel { SettingsViewModel(deps) }
    Page(stringResource(R.string.link), back) {
        Idea(deps, link)
        Gap(Space.l)
        Send(deps, link, model) { }
        Hint(stringResource(R.string.link_other), Modifier.padding(top = Space.m))
        Section(stringResource(R.string.link_pair))
        Pair(deps)
    }
}

/** How it works, and what is missing for it. */
@Composable
private fun ColumnScope.Idea(deps: UiDeps, link: SecondPhone) {
    FlowRow(Modifier.fillMaxWidth(), Arrangement.spacedBy(Space.xl), Arrangement.spacedBy(Space.l), Alignment.CenterVertically) {
        LyingPhone(Modifier.widthIn(min = 260.dp).weight(1f).aspectRatio(1.9f), second = true)
        Text(stringResource(R.string.link_how), Modifier.widthIn(min = 260.dp).weight(1f))
    }
    val grants by deps.system.grants.collectAsStateWithLifecycle()
    val on by link.bluetooth.collectAsStateWithLifecycle()
    val grant = grants[AppPermission.BLUETOOTH]
    if (grant != Grant.GRANTED) {
        Gap(Space.l)
        Note(
            stringResource(R.string.link_allow_why), title = stringResource(R.string.link_allow), icon = Icons.bluetooth,
            action = stringResource(if (grant == Grant.BLOCKED) R.string.ask_settings else R.string.ask_allow),
            onAction = { if (grant == Grant.BLOCKED) deps.system.open(SystemPage.APP) else deps.system.request(AppPermission.BLUETOOTH) },
        )
    } else if (!on) {
        Gap(Space.l)
        Note(stringResource(R.string.link_off), kind = NoteKind.CAUTION, icon = Icons.bluetooth, action = stringResource(R.string.link_settings), onAction = { deps.system.open(SystemPage.BLUETOOTH) })
    }
}

@Composable
private fun Send(deps: UiDeps, link: SecondPhone, model: SettingsViewModel, onPro: () -> Unit) {
    val s by model.settings.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    if (!pro.has(ProFeature.HEAD_UP)) { Locked(ProFeature.HEAD_UP, onCompare = onPro); return }
    val sending by link.sending.collectAsStateWithLifecycle()
    val drive by deps.drive.state.collectAsStateWithLifecycle()
    val state = when (val now = sending) {
        is Sending.Connected -> if (now.name.isEmpty()) stringResource(R.string.link_connected) else stringResource(R.string.link_connected_to, now.name)
        Sending.Waiting -> stringResource(if (drive.phase == DrivePhase.IDLE) R.string.link_ready else R.string.link_waiting)
        Sending.Off -> stringResource(R.string.link_send_text)
    }
    SwitchRow(stringResource(R.string.link_send), s.secondPhone, { on ->
        model.change { it.copy(secondPhone = on) }
        if (on && deps.system.grants.value[AppPermission.BLUETOOTH] == Grant.ASKABLE) deps.system.request(AppPermission.BLUETOOTH)
    }, detail = state, last = true)
}

@Composable
private fun ColumnScope.Show(deps: UiDeps, model: SettingsViewModel, onShow: () -> Unit) {
    val s by model.settings.collectAsStateWithLifecycle()
    val devices by model.devices.collectAsStateWithLifecycle()
    var all by rememberSaveable { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    fun last(d: PairedDevice) = d.address.equals(s.holderPhone, ignoreCase = true)
    val shown = devices.filter { all || it.phone || last(it) }.sortedByDescending(::last)
    Hint(stringResource(if (shown.isEmpty()) R.string.link_none else R.string.link_choose), Modifier.padding(vertical = Space.s))
    for (d in shown) ListRow(
        d.name, icon = if (d.phone) Icons.phone else Icons.bluetooth, detail = if (last(d)) stringResource(R.string.link_last) else null,
        onClick = { scope.launch { deps.settings.update { it.copy(holderPhone = d.address) }; onShow() } },
    )
    // Some phones do not say that they are one.
    if (shown.size < devices.size) TextButton(stringResource(R.string.link_all), { all = true }, Modifier.offset(x = -Space.s))
    SwitchRow(stringResource(R.string.head_up_flip), s.headUpFlipped, { v -> model.change { it.copy(headUpFlipped = v) } }, detail = stringResource(R.string.head_up_flip_detail), last = true)
}

@Composable
private fun Pair(deps: UiDeps) {
    Hint(stringResource(R.string.link_pair_text), Modifier.padding(vertical = Space.s))
    Gap(Space.s)
    Button(stringResource(R.string.link_settings), { deps.system.open(SystemPage.BLUETOOTH) }, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.bluetooth)
}
