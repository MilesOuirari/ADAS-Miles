package com.adasmiles.ui.home

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.ProFeature
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Covered
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R
import com.adasmiles.ui.Routes
import com.adasmiles.ui.Scene
import com.adasmiles.ui.SceneLook
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Figures
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.IntoSky
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.largeText
import com.adasmiles.ui.design.sky
import com.adasmiles.ui.design.softEdges
import com.adasmiles.ui.drive.DestinationPanel
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.trips.TripRow

/** Own car on the road and the button to drive off. Everything else is below. */
@Composable
fun HomeScreen(deps: UiDeps, night: Boolean, onDestination: (String?) -> Unit, go: (String) -> Unit) {
    val model = milesModel { HomeViewModel(deps, it) }
    val ui by model.ui.collectAsStateWithLifecycle()
    val car by deps.cars.active.collectAsStateWithLifecycle()
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    val choosing by model.choosing.collectAsStateWithLifecycle()

    if (choosing) {
        val places by model.places.collectAsStateWithLifecycle()
        BackHandler { model.choose(false) }
        DestinationPanel(places, typing = true, noMapApp = false, onGo = { onDestination(it); model.choose(false); if (!model.start()) onDestination(null) }, onBack = { model.choose(false) })
        return
    }
    val hero = @Composable { m: Modifier, covered: Covered, foot: Float? ->
        Box(m) {
            deps.views.Scene(Scene.Parked, SceneLook(night = night, paint = car.paint, covered = covered), Modifier.fillMaxSize())
            Box(Modifier.fillMaxWidth().height(96.dp).background(Brush.verticalGradient(listOf(Miles.colors.skyTop, Miles.colors.skyTop.copy(alpha = 0f)))))
            IntoSky(foot)
            val name = @Composable { m: Modifier -> Text(car.name.ifBlank { stringResource(R.string.app_name) }, m.semantics { heading() }, style = Type.title) }
            val help = @Composable { AccidentHelp { go(Routes.ACCIDENTS) } }
            val top = Modifier.windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal)).padding(horizontal = Space.page, vertical = Space.l)
            if (largeText()) Column(top, Arrangement.spacedBy(Space.m)) { name(Modifier); help() }
            else Row(top, Arrangement.spacedBy(Space.m)) { name(Modifier.weight(1f)); help() }
        }
    }
    val below: @Composable ColumnScope.() -> Unit = {
        Button(stringResource(R.string.home_start), { onDestination(null); model.start() }, Modifier.fillMaxWidth(), icon = Icons.wheel, minHeight = 84.dp)
        Gap(Space.m)
        val others = @Composable { m: Modifier ->
            Button(stringResource(R.string.home_destination), { model.choose(true) }, m, ButtonKind.PLAIN, Icons.pin)
            Button(stringResource(R.string.home_demo), model::demo, m, ButtonKind.PLAIN, Icons.play)
        }
        if (largeText()) Column(verticalArrangement = Arrangement.spacedBy(Space.m)) { others(Modifier.fillMaxWidth()) }
        else Row(horizontalArrangement = Arrangement.spacedBy(Space.m)) { others(Modifier.weight(1f)) }
        for (h in ui.hints) { Gap(Space.m); HintNote(h, ui, car.id, model, go) }

        val last = ui.lastTrip
        val costs = pro.has(ProFeature.TRIP_COST)
        Section(stringResource(R.string.home_last_trip), trailing = if (last != null) ({ TextButton(stringResource(R.string.home_all_trips), { go(Routes.TRIPS) }) }) else null)
        if (last == null) Hint(stringResource(R.string.home_no_trips)) else TripRow(last, costs, { go(Routes.trip(last.id)) }, last = true)

        val f = format
        if (ui.sum.trips > 0) {
            Section(f.month(ui.month))
            Gap(Space.s)
            val per100 = ui.sum.per100Km
            val energy = ui.energy
            Figures(
                *listOfNotNull(
                    if (costs) Measure(f.money(ui.sum.cost), "") to stringResource(R.string.home_cost) else null,
                    if (costs && per100 != null && energy != null) f.use(per100, energy) to stringResource(R.string.home_use) else null,
                    f.distance(ui.sum.metres) to pluralStringResource(R.plurals.home_distance, ui.sum.trips, ui.sum.trips),
                    Measure(f.duration(ui.sum.seconds), "") to stringResource(R.string.home_time),
                ).toTypedArray(),
            )
        }
    }
    BoxWithConstraints(Modifier.fillMaxSize().sky()) {
        val height = maxHeight
        val scroll = rememberScrollState()
        if (maxWidth > maxHeight && maxWidth >= 600.dp) Row(Modifier.fillMaxSize()) {
            hero(Modifier.weight(1f).fillMaxHeight(), Covered(top = 0.1f), null)
            Column(
                Modifier.weight(1f).widthIn(max = Space.column).softEdges(scroll).verticalScroll(scroll).windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Vertical + WindowInsetsSides.End))
                    .padding(Space.page), content = below,
            )
        } else Column(Modifier.fillMaxSize().verticalScroll(scroll), horizontalAlignment = Alignment.CenterHorizontally) {
            // Leaves room for the start button on the first page of every phone.
            val high = (height * 0.46f).coerceIn(220.dp, 620.dp)
            hero(Modifier.fillMaxWidth().height(high), Covered(top = 0.08f), high / height)
            Column(Modifier.widthIn(max = Space.column).fillMaxWidth().padding(horizontal = Space.page).padding(top = Space.l, bottom = Space.xl), content = below)
        }
    }
}

/** Small, but always there: after an accident nobody searches in menus. */
@Composable
private fun AccidentHelp(onClick: () -> Unit) = Row(
    Modifier.heightIn(min = Space.touch).clip(CircleShape).background(Miles.colors.panel).border(Space.hair, Miles.colors.outline, CircleShape)
        .clickable(role = Role.Button, onClick = onClick).padding(start = Space.m, end = Space.l),
    Arrangement.spacedBy(Space.s), Alignment.CenterVertically,
) {
    Icon(Icons.help, null)
    Text(stringResource(R.string.accident_help), style = Type.small.copy(fontWeight = FontWeight.SemiBold))
}

@Composable
private fun HintNote(h: HomeHint, ui: HomeUi, car: Long, model: HomeViewModel, go: (String) -> Unit) {
    val allow = stringResource(R.string.ask_allow)
    when (h) {
        HomeHint.ALLOW_CAMERA -> Note(stringResource(R.string.ask_camera_without), kind = NoteKind.CAUTION, icon = Icons.camera, action = allow, onAction = { model.allow(AppPermission.CAMERA) })
        HomeHint.ALLOW_LOCATION -> Note(stringResource(R.string.ask_location_without), kind = NoteKind.CAUTION, icon = Icons.satellite, action = allow, onAction = { model.allow(AppPermission.LOCATION) })
        HomeHint.LOCATION_OFF -> Note(stringResource(R.string.hint_location_off), kind = NoteKind.CAUTION, icon = Icons.satellite, action = stringResource(R.string.hint_switch_on), onAction = model::openLocation)
        HomeHint.ALLOW_NOTIFICATIONS -> Note(stringResource(R.string.ask_notifications_without), icon = Icons.bell, action = allow, onAction = { model.allow(AppPermission.NOTIFICATIONS) })
        HomeHint.STORAGE_FULL -> Note(stringResource(R.string.hint_storage), kind = NoteKind.CAUTION, icon = Icons.storage)
        HomeHint.TOO_HOT -> Note(stringResource(R.string.hint_hot), kind = NoteKind.CAUTION, icon = Icons.heat)
        HomeHint.NO_GYROSCOPE -> Note(stringResource(R.string.hint_gyroscope), icon = Icons.phone)
        HomeHint.CAMERA_BROKEN -> Note(stringResource(R.string.hint_camera), kind = NoteKind.CAUTION, icon = Icons.camera)
        HomeHint.SET_UP_CAR -> Note(stringResource(R.string.hint_car), icon = Icons.car, action = stringResource(R.string.hint_car_action), onAction = { go(Routes.carEdit(car)) })
        HomeHint.TRIAL_ENDS -> Note(pluralStringResource(R.plurals.hint_trial, ui.trialDays, ui.trialDays), icon = Icons.info, action = stringResource(R.string.pro_compare), onAction = { go(Routes.PRO) })
        HomeHint.OPEN_TRIPS -> Note(pluralStringResource(R.plurals.hint_open, ui.openTrips, ui.openTrips), icon = Icons.book, action = stringResource(R.string.hint_open_action), onAction = { go(Routes.TRIPS) })
    }
}
