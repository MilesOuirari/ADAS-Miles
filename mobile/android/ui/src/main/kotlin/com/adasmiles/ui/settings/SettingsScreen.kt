package com.adasmiles.ui.settings

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.rememberSliderState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.ProFeature
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Shapes
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.SwitchRow
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.offroad.OffRoadSection
import com.adasmiles.ui.offroad.withCameraOnly
import com.adasmiles.ui.pro.planText
import java.util.Currency
import kotlin.math.abs

@Composable
fun SettingsScreen(deps: UiDeps, go: (String) -> Unit) {
    val model = milesModel { SettingsViewModel(deps) }
    val s by model.settings.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    var currency by rememberSaveable { mutableStateOf(false) }
    var device by rememberSaveable { mutableStateOf(false) }
    var video by rememberSaveable { mutableStateOf(false) }
    val more = @Composable { Icon(Icons.next, null, tint = Miles.colors.faint) }
    Page(stringResource(R.string.settings)) {
        ListRow(stringResource(R.string.pro), detail = planText(pro), icon = Icons.key, onClick = { go(Routes.PRO) }, trailing = { more() })
        ListRow(stringResource(R.string.warnings), detail = stringResource(R.string.warnings_about), icon = Icons.bell, onClick = { go(Routes.WARNINGS) }, last = true, trailing = { more() })

        Section(stringResource(R.string.set_display))
        Named(stringResource(R.string.set_look)) { Choice(Look.entries, s.look, { stringResource(when (it) { Look.AUTO -> R.string.look_auto; Look.DAY -> R.string.look_day; Look.NIGHT -> R.string.look_night }) }, { v -> model.change { it.copy(look = v) } }) }
        Named(stringResource(R.string.set_units)) { Choice(listOf(false, true), s.miles, { stringResource(if (it) R.string.units_miles else R.string.units_km) }, { v -> model.change { it.copy(miles = v) } }) }
        ListRow(stringResource(R.string.set_currency), detail = currencyName(s.currency), onClick = { currency = true }, trailing = { more() }, modifier = Modifier.padding(top = Space.s))
        SwitchRow(stringResource(R.string.set_surroundings), s.surroundings, { v -> model.change { it.copy(surroundings = v) } }, detail = stringResource(R.string.set_surroundings_text))
        SwitchRow(stringResource(R.string.set_saving), s.powerSaving, { v -> model.change { it.copy(powerSaving = v) } }, detail = stringResource(R.string.set_saving_text), last = !pro.has(ProFeature.HEAD_UP) && deps.secondPhone == null)
        if (pro.has(ProFeature.HEAD_UP)) SwitchRow(stringResource(R.string.set_flipped), s.headUpFlipped, { v -> model.change { it.copy(headUpFlipped = v) } }, detail = stringResource(R.string.set_flipped_text), last = deps.secondPhone == null)
        if (deps.secondPhone != null) ListRow(stringResource(R.string.link), detail = stringResource(R.string.link_text), icon = Icons.phone, onClick = { go(Routes.SECOND_PHONE) }, last = true, trailing = { more() })

        Section(stringResource(R.string.set_trips))
        SwitchRow(stringResource(R.string.set_record), s.recordTrips, { v -> model.change { it.copy(recordTrips = v) } }, detail = stringResource(R.string.set_record_text))
        SwitchRow(stringResource(R.string.set_places), s.savePlaces, { v -> model.change { it.copy(savePlaces = v) } }, detail = stringResource(R.string.set_places_text), enabled = s.recordTrips)
        Named(stringResource(R.string.set_keep), stringResource(R.string.set_keep_text)) {
            Choice(KEEP_DAYS, KEEP_DAYS.minBy { if (s.keepReplayDays == 0) it else if (it == 0) Int.MAX_VALUE else abs(it - s.keepReplayDays) }, { if (it == 0) stringResource(R.string.keep_always) else pluralStringResource(R.plurals.keep_days, it, it) }, { v -> model.change { it.copy(keepReplayDays = v) } })
        }

        Section(stringResource(R.string.set_start))
        val name = model.devices.collectAsStateWithLifecycle().value.find { it.address.equals(s.autoStartDevice, ignoreCase = true) }?.name
        ListRow(
            stringResource(R.string.set_bluetooth), icon = Icons.bluetooth, detail = if (s.autoStartDevice.isEmpty()) stringResource(R.string.set_bluetooth_off) else stringResource(R.string.set_bluetooth_on, name ?: s.autoStartDevice),
            onClick = { device = true }, last = true, trailing = { more() },
        )

        Section(stringResource(R.string.incident_video))
        SwitchRow(stringResource(R.string.incident_keep), s.incidentVideo, { v -> if (v) video = true else model.change { it.copy(incidentVideo = false) } }, detail = stringResource(R.string.incident_about), last = deps.incidents == null)
        if (deps.incidents != null) ListRow(stringResource(R.string.incidents), icon = Icons.record, onClick = { go(Routes.INCIDENTS) }, last = true, trailing = { more() })

        if (deps.offRoad != null) OffRoadSection(s, model::change, go)

        Section(stringResource(R.string.set_app))
        ListRow(stringResource(R.string.accident_help), detail = stringResource(R.string.accident_help_text), icon = Icons.help, onClick = { go(Routes.ACCIDENTS) }, trailing = { more() })
        ListRow(stringResource(R.string.privacy), icon = Icons.shield, onClick = { go(Routes.PRIVACY) }, trailing = { more() })
        ListRow(stringResource(R.string.about), icon = Icons.info, onClick = { go(Routes.ABOUT) }, trailing = { more() })
        SwitchRow(stringResource(R.string.camera_only), s.cameraOnly, { v -> model.change { it.withCameraOnly(v) } }, detail = stringResource(R.string.camera_only_text))
        SwitchRow(stringResource(R.string.set_diagnosis), s.showDiagnostics, { v -> model.change { it.copy(showDiagnostics = v) } }, detail = stringResource(R.string.set_diagnosis_text), last = deps.chips == null)
        if (deps.chips != null) ListRow(stringResource(R.string.chips), detail = stringResource(R.string.chips_row), icon = Icons.phone, onClick = { go(Routes.CHIPS) }, last = true, trailing = { more() })
    }
    if (currency) {
        val locale = LocalConfiguration.current.locales[0]
        val own = runCatching { Currency.getInstance(locale).currencyCode }.getOrNull()
        Pick(stringResource(R.string.set_currency), currencies(own), s.currency, { currencyName(it) }, { v -> model.change { it.copy(currency = v) }; currency = false }) { currency = false }
    }
    if (device) DeviceDialog(deps, model, s.autoStartDevice) { device = false }
    // Recording other people in traffic is sensitive: it is switched on only after these words.
    if (video) Confirm(stringResource(R.string.incident_title), stringResource(R.string.incident_law), stringResource(R.string.incident_on), { model.change { it.copy(incidentVideo = true) }; video = false }, { video = false }, danger = false)
}

private val KEEP_DAYS = listOf(30, 90, 365, 0)

@Composable
private fun currencyName(code: String): String {
    val locale = LocalConfiguration.current.locales[0]
    return runCatching { Currency.getInstance(code) }.getOrNull()?.let { "${it.getDisplayName(locale)} (${if (code == "EUR") "€" else it.getSymbol(locale)})" } ?: code
}

@Composable
internal fun Named(name: String, detail: String? = null, content: @Composable () -> Unit) {
    Text(name, Modifier.padding(top = Space.m, bottom = if (detail == null) Space.s else 2.dp))
    if (detail != null) Hint(detail, Modifier.padding(bottom = Space.s))
    content()
    Gap(Space.s)
}

/** One of several, in a window of its own. */
@Composable
private fun <T> Pick(title: String, options: List<T>, chosen: T, label: @Composable (T) -> String, onChoose: (T) -> Unit, onDismiss: () -> Unit) = AlertDialog(
    onDismiss, title = { Text(title) }, shape = Shapes.panel, confirmButton = { TextButton(stringResource(R.string.cancel), onDismiss) },
    text = {
        Column(Modifier.heightIn(max = 420.dp).verticalScroll(rememberScrollState())) {
            for (o in options) ListRow(label(o), onClick = { onChoose(o) }, last = o == options.last(), trailing = if (o == chosen) ({ Icon(Icons.check, stringResource(R.string.chosen), tint = Miles.colors.accentInk) }) else null)
        }
    },
)

@Composable
private fun DeviceDialog(deps: UiDeps, model: SettingsViewModel, chosen: String, onDismiss: () -> Unit) {
    val grants by deps.system.grants.collectAsStateWithLifecycle()
    val devices by model.devices.collectAsStateWithLifecycle()
    val grant = grants[AppPermission.BLUETOOTH]
    val off = stringResource(R.string.set_bluetooth_none)
    if (grant == Grant.GRANTED) {
        val options = listOf("") + devices.map { it.address }
        Pick(stringResource(R.string.set_bluetooth), options, options.find { it.equals(chosen, ignoreCase = true) } ?: "", { a -> devices.find { it.address == a }?.name ?: off }, { v -> model.change { it.copy(autoStartDevice = v) }; onDismiss() }, onDismiss)
    } else AlertDialog(
        onDismiss, title = { Text(stringResource(R.string.ask_bluetooth)) }, shape = Shapes.panel, text = { Text(stringResource(R.string.ask_bluetooth_why), style = Type.body) },
        confirmButton = { if (grant == Grant.BLOCKED) TextButton(stringResource(R.string.ask_settings), { deps.system.open(SystemPage.APP) }) else TextButton(stringResource(R.string.ask_allow), { deps.system.request(AppPermission.BLUETOOTH) }) },
        dismissButton = { TextButton(stringResource(R.string.cancel), onDismiss) },
    )
}

/** Which warnings come, how early and how loud. */
@Composable
fun WarningSettingsScreen(deps: UiDeps, back: () -> Unit) {
    val model = milesModel { SettingsViewModel(deps) }
    val s by model.settings.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    val f = format
    Page(stringResource(R.string.warnings), back) {
        SwitchRow(stringResource(R.string.warn_closing), s.warnClosingIn, { v -> model.change { it.copy(warnClosingIn = v) } }, detail = stringResource(R.string.warn_closing_text))
        SwitchRow(stringResource(R.string.warn_person), s.warnPerson, { v -> model.change { it.copy(warnPerson = v) } }, detail = stringResource(R.string.warn_person_text))
        SwitchRow(stringResource(R.string.warn_close), s.warnTooClose, { v -> model.change { it.copy(warnTooClose = v) } }, detail = stringResource(R.string.warn_close_text))
        if (pro.has(ProFeature.SPEED_LIMITS)) SwitchRow(stringResource(R.string.warn_speed), s.warnSpeeding, { v -> model.change { it.copy(warnSpeeding = v) } }, detail = stringResource(R.string.warn_speed_text))
        SwitchRow(stringResource(R.string.warn_lane), s.warnLaneDrift, { v -> model.change { it.copy(warnLaneDrift = v) } }, detail = stringResource(R.string.warn_lane_text))
        SwitchRow(stringResource(R.string.warn_moved), s.warnLeadMoved, { v -> model.change { it.copy(warnLeadMoved = v) } }, detail = stringResource(R.string.warn_moved_text))
        SwitchRow(stringResource(R.string.warn_rest), s.remindBreak, { v -> model.change { it.copy(remindBreak = v) } }, detail = stringResource(R.string.warn_rest_text), last = true)
        if (!s.warnClosingIn || !s.warnPerson) { Gap(Space.m); Note(stringResource(R.string.warn_off_note)) }

        Section(stringResource(R.string.warn_when))
        Named(stringResource(R.string.warn_early), stringResource(R.string.warn_early_text)) {
            Choice(SENSITIVITY, SENSITIVITY.minBy { abs(it - s.sensitivity) }, { stringResource(when { it < 1 -> R.string.warn_later; it > 1 -> R.string.warn_earlier; else -> R.string.warn_normal }) }, { v -> model.change { it.copy(sensitivity = v) } })
        }
        if (s.warnSpeeding && pro.has(ProFeature.SPEED_LIMITS)) Named(stringResource(R.string.warn_margin), stringResource(R.string.warn_margin_text)) {
            Choice(MARGINS, MARGINS.minBy { abs(it - s.speedMarginKmh) }, { if (it == 0) stringResource(R.string.warn_margin_none) else "${f.number(it.toDouble())}\u00A0km/h" }, { v -> model.change { it.copy(speedMarginKmh = v) } })
        }

        Section(stringResource(R.string.warn_how))
        SwitchRow(stringResource(R.string.warn_sound), s.sound, { v -> model.change { it.copy(sound = v) } })
        if (s.sound) {
            val percent = format.percent(s.volume.toDouble())
            Named(stringResource(R.string.warn_volume), stringResource(R.string.warn_volume_text)) { Volume(s.volume, percent) { v -> model.change { it.copy(volume = v) } } }
        }
        SwitchRow(stringResource(R.string.warn_vibration), s.vibration, { v -> model.change { it.copy(vibration = v) } }, last = true)
    }
}

private val SENSITIVITY = listOf(0.7f, 1f, 1.3f)
private val MARGINS = listOf(0, 3, 5, 10)

@Composable
private fun Volume(value: Float, spoken: String, onChange: (Float) -> Unit) {
    val p = Miles.colors
    val name = stringResource(R.string.warn_volume)
    // Follows the finger at once and is written when it lifts.
    val state = rememberSliderState(value, steps = 9)
    LaunchedEffect(value) { state.value = value }
    Slider(
        state, { state.value = it }, Modifier.fillMaxWidth().semantics { contentDescription = name; stateDescription = spoken }, onValueChangeFinished = { onChange(state.value) },
        colors = SliderDefaults.colors(thumbColor = p.accentInk, activeTrackColor = p.accentInk, inactiveTrackColor = p.outline, activeTickColor = p.accentInk, inactiveTickColor = p.outline),
    )
}
