package com.adasmiles.ui.welcome

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.wrapContentWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Covered
import com.adasmiles.ui.Grant
import com.adasmiles.ui.R
import com.adasmiles.ui.Scene
import com.adasmiles.ui.SceneLook
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.cars.CarForm
import com.adasmiles.ui.cars.CarSearch
import com.adasmiles.ui.cars.Measurements
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.IntoSky
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.sky
import com.adasmiles.ui.design.softEdges
import com.adasmiles.ui.milesModel

/** First start, and later only the safety notice if its text has changed. */
@Composable
fun WelcomeScreen(deps: UiDeps, night: Boolean) {
    val model = milesModel { WelcomeViewModel(deps, it) }
    val index by model.index.collectAsStateWithLifecycle()
    val grants by deps.system.grants.collectAsStateWithLifecycle()
    val step = model.steps[index]
    BackHandler(enabled = index > 0) { model.back() }

    // A permission that was just granted needs no further word.
    val asked = step.permission
    LaunchedEffect(asked, grants[asked]) { if (asked != null && grants[asked] == Grant.GRANTED) model.next() }

    BoxWithConstraints(Modifier.fillMaxSize().sky().imePadding()) {
        val wide = maxWidth > maxHeight && maxWidth >= 600.dp
        val picture: (@Composable (Modifier) -> Unit)? = if (step == Step.SEES || step == Step.READY) ({ m -> deps.views.Scene(Scene.Parked, SceneLook(night = night, covered = Covered(bottom = 0.06f)), m) }) else null
        val body = @Composable { m: Modifier -> key(step) { StepBody(model, step, m) } }
        if (wide) Row(Modifier.fillMaxSize()) {
            if (picture != null) Box(Modifier.weight(0.9f).fillMaxHeight()) { picture(Modifier.fillMaxSize()); IntoSky() }
            Column(Modifier.weight(1.1f).windowInsetsPadding(WindowInsets.safeDrawing), horizontalAlignment = Alignment.CenterHorizontally) {
                Lane(index, model.steps.size, Modifier.widthIn(max = Space.column).padding(horizontal = Space.page).padding(top = Space.l))
                body(Modifier.weight(1f))
                StepButtons(deps, model, step, Modifier.widthIn(max = Space.column), grants, wide = true)
            }
        } else Column(Modifier.fillMaxSize(), horizontalAlignment = Alignment.CenterHorizontally) {
            if (picture != null) Box(Modifier.fillMaxWidth().weight(0.8f)) {
                picture(Modifier.fillMaxSize())
                IntoSky(foot = 0.4f)
                Lane(index, model.steps.size, Modifier.windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal)).padding(horizontal = Space.page, vertical = Space.l))
            } else Lane(index, model.steps.size, Modifier.windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal)).padding(horizontal = Space.page).padding(top = Space.l).widthIn(max = Space.column))
            body(Modifier.weight(1f))
            StepButtons(deps, model, step, Modifier.windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Bottom + WindowInsetsSides.Horizontal)).widthIn(max = Space.column), grants, wide = false)
        }
    }
}

private val Step.permission
    get() = when (this) {
        Step.CAMERA -> AppPermission.CAMERA
        Step.LOCATION -> AppPermission.LOCATION
        Step.NOTIFICATIONS -> AppPermission.NOTIFICATIONS
        else -> null
    }

/** Progress as the lane markings of a road: one dash per step. */
@Composable
private fun Lane(index: Int, count: Int, modifier: Modifier) {
    if (count < 2) return
    val label = stringResource(R.string.step_of, index + 1, count)
    val on = Miles.colors.accentInk
    val off = Miles.colors.outline
    Canvas(modifier.fillMaxWidth().height(8.dp).semantics { contentDescription = label }) {
        val gap = 10.dp.toPx()
        val w = (size.width - gap * (count - 1)) / count
        for (i in 0 until count) {
            val k = if (layoutDirection == LayoutDirection.Rtl) count - 1 - i else i
            val x = k * (w + gap)
            val t = (if (i <= index) 5.dp else 3.dp).toPx()
            drawLine(if (i <= index) on else off, Offset(x + t / 2, center.y), Offset(x + w - t / 2, center.y), t, StrokeCap.Round)
        }
    }
}

@Composable
private fun StepBody(model: WelcomeViewModel, step: Step, modifier: Modifier) {
    val scroll = rememberScrollState()
    Column(
        modifier.padding(top = Space.m).fillMaxWidth().softEdges(scroll).verticalScroll(scroll).wrapContentWidth().widthIn(max = Space.column).fillMaxWidth()
            .padding(horizontal = Space.page).padding(top = Space.m, bottom = Space.l),
    ) {
        @Composable fun title(id: Int) { Text(stringResource(id), Modifier.semantics { heading() }, style = Type.title); Gap(Space.l) }
        when (step) {
            Step.SEES -> {
                title(R.string.sees_title)
                Point(Icons.camera, R.string.sees_camera)
                Point(Icons.closingIn, R.string.sees_warns)
                Point(Icons.fuel, R.string.sees_trips)
            }
            Step.LIMITS -> {
                title(R.string.limits_title)
                Point(Icons.wheel, R.string.limits_control)
                Point(Icons.eyeLimited, R.string.limits_sight)
                Point(Icons.satellite, R.string.limits_estimates)
                Point(Icons.close, R.string.limits_cameras)
            }
            Step.PRIVATE -> {
                title(R.string.private_title)
                Point(Icons.phone, R.string.private_phone)
                Point(Icons.camera, R.string.private_pictures)
                Point(Icons.check, R.string.private_free)
            }
            Step.SAFETY -> SafetyText(stringResource(R.string.safety_title)) {
                val ticked by model.ticked.collectAsStateWithLifecycle()
                Gap(Space.m)
                Tick(ticked, model::tick, stringResource(R.string.safety_accept))
            }
            Step.CAMERA, Step.LOCATION, Step.NOTIFICATIONS -> PermissionText(step.permission!!)
            Step.CAR -> {
                title(R.string.car_title)
                Text(stringResource(R.string.car_why))
                Gap(Space.l)
                CarSearch({ e, german -> model.choose(e, german) })
            }
            Step.MEASURE -> {
                title(R.string.measure_title)
                Text(stringResource(R.string.measure_why))
                Gap(Space.xl)
                Measurements(model.car)
            }
            Step.READY -> {
                title(R.string.ready_title)
                Point(Icons.phone, R.string.ready_holder)
                Point(Icons.road, R.string.ready_learns)
            }
        }
    }
}

/** The whole notice, also shown in the settings. */
@Composable
fun SafetyText(title: String?, below: @Composable () -> Unit = {}) = Column {
    if (title != null) { Text(title, Modifier.semantics { heading() }, style = Type.title); Gap(Space.l) }
    Point(Icons.shield, R.string.safety_assist)
    Point(Icons.wheel, R.string.safety_responsible)
    Point(Icons.phone, R.string.safety_holder)
    Point(Icons.clock, R.string.safety_before)
    below()
}

@Composable
private fun PermissionText(p: AppPermission) {
    val (icon, title, why, without) = when (p) {
        AppPermission.CAMERA -> Ask(Icons.camera, R.string.ask_camera, R.string.ask_camera_why, R.string.ask_camera_without)
        AppPermission.LOCATION -> Ask(Icons.satellite, R.string.ask_location, R.string.ask_location_why, R.string.ask_location_without)
        AppPermission.NOTIFICATIONS -> Ask(Icons.bell, R.string.ask_notifications, R.string.ask_notifications_why, R.string.ask_notifications_without)
        AppPermission.BLUETOOTH -> Ask(Icons.bluetooth, R.string.ask_bluetooth, R.string.ask_bluetooth_why, R.string.ask_bluetooth_without)
    }
    Row(horizontalArrangement = Arrangement.spacedBy(Space.l), verticalAlignment = Alignment.CenterVertically) {
        Icon(icon, null, Modifier.size(40.dp), tint = Miles.colors.accentInk)
        Text(stringResource(title), Modifier.semantics { heading() }, style = Type.title)
    }
    Gap(Space.l)
    Text(stringResource(why))
    Gap(Space.xl)
    Note(stringResource(without), title = stringResource(R.string.ask_without))
}

private data class Ask(val icon: ImageVector, val title: Int, val why: Int, val without: Int)

@Composable
private fun Point(icon: ImageVector, text: Int) = Row(Modifier.fillMaxWidth().padding(vertical = Space.m), Arrangement.spacedBy(Space.l)) {
    Icon(icon, null, Modifier.size(28.dp), tint = Miles.colors.accentInk)
    Text(stringResource(text), Modifier.weight(1f))
}

@Composable
private fun Tick(on: Boolean, onChange: (Boolean) -> Unit, text: String) {
    val p = Miles.colors
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(p.panel).border(if (on) 2.dp else 1.dp, if (on) p.accentInk else p.outline, RoundedCornerShape(14.dp))
            .toggleable(on, role = Role.Checkbox, onValueChange = onChange).heightIn(min = 64.dp).padding(Space.l),
        Arrangement.spacedBy(Space.l), Alignment.CenterVertically,
    ) {
        Box(Modifier.size(28.dp).clip(RoundedCornerShape(8.dp)).background(if (on) p.accent else p.panelHigh).border(1.5.dp, if (on) p.accent else p.outline, RoundedCornerShape(8.dp)), Alignment.Center) {
            if (on) Icon(Icons.check, null, Modifier.size(20.dp), tint = p.onAccent)
        }
        Text(text, Modifier.weight(1f), style = Type.strong)
    }
}

@Composable
private fun StepButtons(deps: UiDeps, model: WelcomeViewModel, step: Step, modifier: Modifier, grants: Map<AppPermission, Grant>, wide: Boolean) = FlowRow(
    modifier.fillMaxWidth().padding(horizontal = Space.page, vertical = Space.m), Arrangement.spacedBy(Space.m, Alignment.CenterHorizontally), Arrangement.spacedBy(Space.m),
    itemVerticalAlignment = Alignment.CenterVertically,
) {
    // Beside each other in landscape, where height is short.
    val full = if (wide) Modifier.weight(1f) else Modifier.fillMaxWidth()
    val ticked by model.ticked.collectAsStateWithLifecycle()
    when (step) {
        Step.SAFETY -> Button(stringResource(R.string.safety_go), model::next, full, enabled = ticked)
        Step.CAMERA, Step.LOCATION, Step.NOTIFICATIONS -> {
            val p = step.permission!!
            if (grants[p] == Grant.BLOCKED) Button(stringResource(R.string.ask_settings), { deps.system.open(if (p == AppPermission.NOTIFICATIONS) SystemPage.NOTIFICATIONS else SystemPage.APP) }, full)
            else Button(stringResource(R.string.ask_allow), { deps.system.request(p) }, full)
            TextButton(stringResource(R.string.ask_later), model::next)
        }
        Step.CAR -> TextButton(stringResource(R.string.car_skip), model::skipCar)
        Step.MEASURE -> {
            // Reads all fields, so the button follows every key.
            val valid = CarForm.Item.entries.map { model.car.item(it).collectAsStateWithLifecycle().value to it }.none { model.car.error(it.second) }
            Button(stringResource(R.string.next), model::next, full, enabled = valid)
        }
        Step.READY -> {
            Button(stringResource(R.string.ready_home), { model.finish(demo = false) }, full)
            Button(stringResource(R.string.ready_demo), { model.finish(demo = true) }, full, ButtonKind.PLAIN, Icons.play)
        }
        else -> Button(stringResource(R.string.next), model::next, full)
    }
}
