package com.adasmiles.ui.trips

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.trip.PracticeLog
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.Empty
import com.adasmiles.ui.design.Figures
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.ListRow
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.format

/** Drives of a learner with an accompanying person: what authorities and driving schools ask for. */
@Composable
fun PracticeScreen(deps: UiDeps, go: (String) -> Unit, back: () -> Unit) {
    val trips by deps.trips.trips.collectAsStateWithLifecycle(emptyList())
    val log = remember(trips) { PracticeLog.of(trips) }
    val german = LocalConfiguration.current.locales[0].language == "de"
    val f = format
    val file = stringResource(R.string.practice_file)
    Page(
        stringResource(R.string.practice), back,
        bottom = if (log.rows.isEmpty()) null else ({ Button(stringResource(R.string.practice_share), { deps.system.shareText("$file.csv", "text/csv", log.csv(german)) }, Modifier.fillMaxWidth(), icon = Icons.share) }),
    ) {
        if (log.rows.isEmpty()) { Empty(Icons.learner, stringResource(R.string.practice_none), stringResource(R.string.practice_none_text), action = stringResource(R.string.practice_choose), onAction = { go(Routes.TRIPS) }); return@Page }
        Text(stringResource(R.string.practice_about))
        Gap(Space.xl)
        val t = log.total
        Figures(
            f.distanceKm(t.distanceKm) to pluralStringResource(R.plurals.practice_drives, t.drives, t.drives),
            Measure(f.duration(t.hours * 3600), "") to stringResource(R.string.practice_time),
            Measure(f.duration(t.nightHours * 3600), "") to stringResource(R.string.practice_night),
            f.distanceKm(t.motorwayKm) to stringResource(R.string.practice_motorway),
        )
        Section(stringResource(R.string.practice_companions))
        val people = log.byCompanion.entries.toList()
        for ((name, s) in people) ListRow(
            name.ifBlank { stringResource(R.string.practice_nobody) }, detail = pluralStringResource(R.plurals.practice_with, s.drives, s.drives, f.distanceKm(s.distanceKm).toString(), f.duration(s.hours * 3600)), last = name == people.last().key,
        )
        Section(stringResource(R.string.trips))
        val byId = trips.associateBy { it.id }
        for (r in log.rows.reversed()) byId[r.tripId]?.let { TripRow(it, showCost = false, onClick = { go(Routes.trip(it.id)) }, last = r === log.rows.first()) }
    }
}
