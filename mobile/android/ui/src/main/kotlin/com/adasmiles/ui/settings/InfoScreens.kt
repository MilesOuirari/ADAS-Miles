package com.adasmiles.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalResources
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Empty
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.ShareFailed
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.SwitchRow
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.welcome.SafetyText
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** What stays on the phone, what leaves it and when. */
@Composable
fun PrivacyScreen(deps: UiDeps, go: (String) -> Unit, back: () -> Unit) {
    val model = milesModel { SettingsViewModel(deps) }
    val s by model.settings.collectAsStateWithLifecycle()
    var deleting by rememberSaveable { mutableStateOf(false) }
    Page(stringResource(R.string.privacy), back) {
        Fact(Icons.phone, R.string.privacy_phone, R.string.privacy_phone_text)
        Fact(Icons.camera, R.string.privacy_camera, R.string.privacy_camera_text)
        Fact(Icons.route, R.string.privacy_trips, R.string.privacy_trips_text)
        Fact(Icons.pin, R.string.privacy_places, R.string.privacy_places_text)
        SwitchRow(stringResource(R.string.set_places), s.savePlaces, { v -> model.change { it.copy(savePlaces = v) } }, last = true)
        Fact(Icons.key, R.string.privacy_store, R.string.privacy_store_text)
        Fact(Icons.share, R.string.privacy_share, R.string.privacy_share_text)
        Fact(Icons.help, R.string.accident_help, R.string.privacy_accident_text)
        Fact(Icons.record, R.string.privacy_video, R.string.privacy_video_text)
        Fact(Icons.mountains, R.string.offroad, R.string.privacy_offroad_text)
        Fact(Icons.bluetooth, R.string.link, R.string.privacy_link_text)
        Section(stringResource(R.string.privacy_delete))
        Hint(stringResource(R.string.privacy_delete_text), Modifier.padding(vertical = Space.s))
        Button(stringResource(R.string.privacy_delete_button), { deleting = true }, Modifier.fillMaxWidth(), ButtonKind.PLAIN, Icons.trash)
    }
    if (deleting) Confirm(stringResource(R.string.privacy_delete_ask), stringResource(R.string.privacy_delete_ask_text), stringResource(R.string.delete), { deleting = false; model.deleteTrips() }, { deleting = false })
}

@Composable
private fun Fact(icon: ImageVector, title: Int, text: Int) = Row(Modifier.fillMaxWidth().padding(vertical = Space.m), Arrangement.spacedBy(Space.l)) {
    Icon(icon, null, Modifier.size(24.dp), tint = Miles.colors.accentInk)
    Column(Modifier.weight(1f), Arrangement.spacedBy(Space.xs)) {
        Text(stringResource(title), style = Type.strong)
        Text(stringResource(text), style = Type.small, color = Miles.colors.quiet)
    }
}

/** What the app is, what it is not, and its version. */
@Composable
fun AboutScreen(deps: UiDeps, go: (String) -> Unit, back: () -> Unit) = Page(stringResource(R.string.about), back) {
    Text(stringResource(R.string.about_text))
    if (deps.version.isNotBlank()) Hint(stringResource(R.string.about_version, deps.version), Modifier.padding(top = Space.s))
    if (deps.provider.isNotBlank()) {
        Section(stringResource(R.string.about_provider))
        Text(deps.provider, Modifier.padding(top = Space.s))
    }
    Section(stringResource(R.string.safety_title))
    SafetyText(null)
    Section(stringResource(R.string.about_sees))
    Text(stringResource(R.string.about_sees_text), Modifier.padding(top = Space.s))
    Section(stringResource(R.string.about_misses))
    Text(stringResource(R.string.about_misses_text), Modifier.padding(top = Space.s))
    Text(stringResource(R.string.about_street), Modifier.padding(top = Space.s))
    Section(stringResource(R.string.about_knows))
    Text(stringResource(R.string.about_limits), Modifier.padding(top = Space.s))
    Gap(Space.l)
    ListRow(stringResource(R.string.licences), icon = Icons.file, onClick = { go(Routes.LICENCES) }, trailing = { Icon(Icons.next, null, tint = Miles.colors.faint) })
    ListRow(stringResource(R.string.privacy), icon = Icons.shield, onClick = { go(Routes.PRIVACY) }, last = true, trailing = { Icon(Icons.next, null, tint = Miles.colors.faint) })
}

/** One thing made by others. The list is a text file: name, source and licence in one line, fields split by "|". */
data class Licence(val name: String, val source: String, val licence: String, val holder: String)

/** The list, then the texts of the licences, each after a line "== name". */
class Licences(val parts: List<Licence>, val texts: Map<String, String>) {
    companion object {
        fun parse(file: String): Licences {
            val blocks = file.trim().split(Regex("(?m)^== ")).map(String::trim)
            val parts = blocks.first().lines().filter { it.isNotBlank() && !it.startsWith("#") }.map { l -> l.split("|").map(String::trim).let { Licence(it[0], it[1], it[2], it[3]) } }
            return Licences(parts, blocks.drop(1).associate { it.substringBefore('\n').trim() to flow(it.substringAfter('\n')) })
        }

        /** The texts are broken for 80 columns; a phone has fewer. */
        private fun flow(text: String) = text.trim().split(Regex("\\n\\s*\\n")).joinToString("\n\n") { p -> p.lines().joinToString(" ") { it.trim() }.trim('-', ' ') }.replace(Regex("\n{3,}"), "\n\n")
    }
}

@Composable
fun LicencesScreen(back: () -> Unit) {
    val resources = LocalResources.current
    val list by produceState<Licences?>(null) { value = withContext(Dispatchers.IO) { Licences.parse(resources.openRawResource(R.raw.licences).bufferedReader().use { it.readText() }) } }
    var open by rememberSaveable { mutableStateOf("") }
    val l = list
    if (open.isNotEmpty() && l != null) { Page(open, { open = "" }) { Text(l.texts[open] ?: "", style = Type.small) }; return }
    Page(stringResource(R.string.licences), back) {
        Text(stringResource(R.string.licences_text))
        if (l == null) return@Page
        Section(stringResource(R.string.licences_parts))
        for (p in l.parts) ListRow(p.name, detail = listOf(p.holder, p.source, p.licence).filter { it.isNotBlank() }.joinToString("\n"), last = p === l.parts.last())
        Section(stringResource(R.string.licences_texts))
        for (t in l.texts.keys) ListRow(t, icon = Icons.file, onClick = { open = t }, last = t == l.texts.keys.last())
    }
}

/** Videos that were saved after hard braking or by hand. */
@Composable
fun IncidentsScreen(deps: UiDeps, back: () -> Unit) {
    val shelf = deps.incidents
    val clips by (shelf?.clips ?: flowOf(emptyList())).collectAsStateWithLifecycle(null)
    val scope = rememberCoroutineScope()
    var deleting by rememberSaveable { mutableLongStateOf(0) }
    var failed by rememberSaveable { mutableStateOf(false) }
    val f = format
    Page(stringResource(R.string.incidents), back) {
        val list = clips ?: return@Page
        if (shelf == null || list.isEmpty()) { Empty(Icons.record, stringResource(R.string.incidents_none), stringResource(R.string.incidents_none_text)); return@Page }
        Note(stringResource(R.string.incidents_text))
        Gap(Space.m)
        for (c in list.sortedByDescending { it.timeMillis }) {
            val t = Format.at(c.timeMillis)
            Row(Modifier.fillMaxWidth().heightIn(min = 72.dp).padding(vertical = Space.s), Arrangement.spacedBy(Space.xs), Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(stringResource(R.string.incident_when, f.dayYear(t), f.clock(t)))
                    Hint(stringResource(if (c.kept) R.string.incident_kept else R.string.incident_temporary, f.number(c.seconds)))
                }
                IconButton(if (c.kept) Icons.lock else Icons.clock, stringResource(if (c.kept) R.string.incident_release else R.string.incident_keep_clip), { scope.launch { deps.disk.write { shelf.keep(c.id, !c.kept) } } }, tint = if (c.kept) Miles.colors.accentInk else Miles.colors.quiet)
                IconButton(Icons.share, stringResource(R.string.share), { scope.launch { shelf.share(c.id)?.let { deps.system.share(it, "video/mp4") } ?: run { failed = true } } })
                IconButton(Icons.trash, stringResource(R.string.delete), { deleting = c.id })
            }
        }
    }
    if (deleting != 0L) Confirm(stringResource(R.string.incident_delete), stringResource(R.string.incident_delete_text), stringResource(R.string.delete), { val id = deleting; deleting = 0; scope.launch { deps.disk.write { shelf?.delete(id) } } }, { deleting = 0 })
    if (failed) ShareFailed { failed = false }
}
