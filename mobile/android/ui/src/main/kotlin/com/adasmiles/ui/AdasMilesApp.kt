package com.adasmiles.ui

import androidx.activity.compose.LocalActivity
import androidx.activity.compose.LocalOnBackPressedDispatcherOwner
import androidx.compose.foundation.background
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.movableContentOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.createSavedStateHandle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import androidx.navigation.NavHostController
import androidx.navigation.NavType
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.currentBackStackEntryAsState
import androidx.navigation.compose.rememberNavController
import androidx.navigation.navArgument
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.Settings
import com.adasmiles.trip.Sky
import com.adasmiles.ui.accident.AccidentScreen
import com.adasmiles.ui.accident.AccidentsScreen
import com.adasmiles.ui.cars.CarEditScreen
import com.adasmiles.ui.cars.CarScreen
import com.adasmiles.ui.cars.FillUpScreen
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.MilesTheme
import com.adasmiles.ui.design.NoRoom
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.drive.DriveHost
import com.adasmiles.ui.home.HomeScreen
import com.adasmiles.ui.link.ReceiverScreen
import com.adasmiles.ui.link.SecondPhoneScreen
import com.adasmiles.ui.offroad.OffRoadNoticeScreen
import com.adasmiles.ui.offroad.RecordingsScreen
import com.adasmiles.ui.pro.ProScreen
import com.adasmiles.ui.settings.AboutScreen
import com.adasmiles.ui.settings.ChipsScreen
import com.adasmiles.ui.settings.IncidentsScreen
import com.adasmiles.ui.settings.LicencesScreen
import com.adasmiles.ui.settings.PrivacyScreen
import com.adasmiles.ui.settings.SettingsScreen
import com.adasmiles.ui.settings.WarningSettingsScreen
import com.adasmiles.ui.trips.LogbookScreen
import com.adasmiles.ui.trips.PracticeScreen
import com.adasmiles.ui.trips.ReplayScreen
import com.adasmiles.ui.trips.TripScreen
import com.adasmiles.ui.trips.TripsScreen
import com.adasmiles.ui.welcome.TERMS_VERSION
import com.adasmiles.ui.welcome.WelcomeScreen
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map

/** Which of its faces the app shows. */
enum class Stage { WELCOME, DRIVE, APP }

/**
 * A running drive always comes first: nothing may cover the warnings. Without the safety notice accepted no other
 * page opens, also after its text has changed.
 */
fun stageOf(settings: Settings, phase: DrivePhase): Stage = when {
    phase != DrivePhase.IDLE -> Stage.DRIVE
    !settings.onboardingDone || settings.acceptedTermsVersion < TERMS_VERSION -> Stage.WELCOME
    else -> Stage.APP
}

/**
 * True once the driver has accepted the safety notice. Whoever starts a drive without the screens, for example when
 * the phone connects to the car, has to ask this first.
 */
fun mayDrive(settings: Settings) = settings.onboardingDone && settings.acceptedTermsVersion >= TERMS_VERSION

/** Night or day look. On the road the sun decides, as in a car; elsewhere the phone. */
internal fun isNight(look: Look, phone: Boolean, state: DriveState, now: Long): Boolean = when (look) {
    Look.DAY -> false
    Look.NIGHT -> true
    Look.AUTO -> {
        val r = state.reading?.takeUnless { it.demo }
        val lat = r?.latitude
        val lon = r?.longitude
        if (lat != null && lon != null) Sky.isNight(now, lat, lon) else phone
    }
}

/** The whole app. Call it once from the activity. */
@Composable
fun AdasMilesApp(deps: UiDeps, info: WindowInfo = WindowInfo()) {
    val settings by deps.settings.settings.collectAsStateWithLifecycle()
    val phase by phaseOf(deps)
    val full by deps.disk.full.collectAsStateWithLifecycle()
    val dark = isSystemInDarkTheme()
    val night by remember(deps, settings.look, dark) {
        deps.drive.state.map { isNight(settings.look, dark, it, deps.now()) }.distinctUntilChanged()
    }.collectAsStateWithLifecycle(isNight(settings.look, dark, deps.drive.state.value, deps.now()))

    // Chosen before the start; handed to the map app as soon as the drive runs.
    var destination by rememberSaveable { mutableStateOf<String?>(null) }
    val pages = rememberSaveableStateHolder()
    // Clock and battery of the system stay readable when the look differs from that of the phone.
    val window = LocalActivity.current?.window
    if (window != null) SideEffect {
        WindowCompat.getInsetsController(window, window.decorView).run { isAppearanceLightStatusBars = !night; isAppearanceLightNavigationBars = !night }
    }
    MilesTheme(night) {
        CompositionLocalProvider(LocalFormat provides rememberFormat(settings)) {
            Box(Modifier.fillMaxSize().background(Miles.colors.skyLow)) {
                val stage = stageOf(settings, phase)
                when (stage) {
                    Stage.DRIVE -> DriveHost(deps, night, info.pictureInPicture, destination, { destination = null })
                    Stage.WELCOME -> WelcomeScreen(deps, night)
                    Stage.APP -> if (info.pictureInPicture) deps.views.Scene(Scene.Parked, SceneLook(night = night, simple = true), Modifier.fillMaxSize())
                    else pages.SaveableStateProvider("pages") { Pages(deps, night) { destination = it } }
                }
                // Asks for nothing that could not wait until the drive is over.
                if (full && stage != Stage.DRIVE) NoRoom(deps.disk::seen)
            }
        }
    }
}

@Composable
private fun phaseOf(deps: UiDeps) = remember(deps) { deps.drive.state.map { it.phase }.distinctUntilChanged() }
    .collectAsStateWithLifecycle(deps.drive.state.value.phase)

/** Addresses of the pages. */
internal object Routes {
    const val HOME = "home"
    const val TRIPS = "trips"
    const val CAR = "car"
    const val SETTINGS = "settings"
    const val PRO = "pro"
    const val LOGBOOK = "logbook"
    const val PRACTICE = "practice"
    const val WARNINGS = "warnings"
    const val PRIVACY = "privacy"
    const val LICENCES = "licences"
    const val ABOUT = "about"
    const val CHIPS = "chips"
    const val INCIDENTS = "incidents"
    /** What to know before the mode is switched on. */
    const val OFF_ROAD = "offroad"
    const val RECORDINGS = "recordings"
    const val SECOND_PHONE = "secondphone"
    const val HEAD_UP = "headup"
    const val ACCIDENTS = "accidents"
    fun accident(id: Long, first: AccidentStep) = "accident/$id/$first"
    fun trip(id: Long) = "trip/$id"
    const val REPLAY = "replay/{id}"
    fun replay(id: Long) = "replay/$id"
    /** 0 = a new car. */
    fun carEdit(id: Long) = "caredit/$id"
    fun fillUp(carId: Long) = "fillup/$carId"
}

private enum class Tab(val route: String, val label: Int, val icon: ImageVector) {
    HOME(Routes.HOME, R.string.tab_home, Icons.road),
    TRIPS(Routes.TRIPS, R.string.tab_trips, Icons.route),
    CAR(Routes.CAR, R.string.tab_car, Icons.car),
    SETTINGS(Routes.SETTINGS, R.string.tab_settings, Icons.sliders),
}

/** The tab a page belongs to. */
private fun tabOf(route: String?): Tab? = when (route?.substringBefore('/')) {
    null -> null
    Routes.HOME, Routes.ACCIDENTS, "accident" -> Tab.HOME
    Routes.TRIPS, Routes.LOGBOOK, Routes.PRACTICE, "trip" -> Tab.TRIPS
    Routes.CAR, "caredit", "fillup" -> Tab.CAR
    else -> Tab.SETTINGS
}

@Composable
private fun Pages(deps: UiDeps, night: Boolean, onDestination: (String?) -> Unit) {
    val nav = rememberNavController()
    val finished by remember(deps) { deps.drive.state.map { it.finishedTrip }.distinctUntilChanged() }.collectAsStateWithLifecycle(null)
    // After a drive its summary opens, once.
    LaunchedEffect(finished) {
        val id = finished ?: return@LaunchedEffect
        nav.navigate(Routes.trip(id)) { popUpTo(Routes.HOME) }
        deps.drive.finishedTripSeen()
    }
    val route = nav.currentBackStackEntryAsState().value?.destination?.route
    val dark by rememberUpdatedState(night)
    val choose by rememberUpdatedState(onDestination)
    // The same graph beside or above the tabs. Built at each place anew, it would forget open dialogs and what is chosen in
    // a list as soon as the phone is turned or the tabs disappear.
    val graph = remember(deps, nav) { movableContentOf { Graph(deps, nav, dark) { choose(it) } } }
    BoxWithConstraints(Modifier.fillMaxSize()) {
        // These need the whole window.
        val rail = maxWidth >= 600.dp && route != Routes.REPLAY && route != Routes.HEAD_UP
        val tab = Tab.entries.find { it.route == route }
        if (rail) Row(Modifier.fillMaxSize()) {
            Tabs(tabOf(route), nav, rail = true)
            Box(Modifier.weight(1f).consumeWindowInsets(WindowInsets.safeDrawing.only(WindowInsetsSides.Start))) { graph() }
        } else Column(Modifier.fillMaxSize()) {
            Box(Modifier.weight(1f).then(if (tab != null) Modifier.consumeWindowInsets(WindowInsets.safeDrawing.only(WindowInsetsSides.Bottom)) else Modifier)) { graph() }
            if (tab != null) Tabs(tab, nav, rail = false)
        }
    }
}

@Composable
private fun Tabs(chosen: Tab?, nav: NavHostController, rail: Boolean) {
    val p = Miles.colors
    val keys = LocalOnBackPressedDispatcherOwner.current?.onBackPressedDispatcher
    // The names grow with the font setting as far as the longest one fits, and all by the same amount.
    val measurer = rememberTextMeasurer()
    val names = Tab.entries.map { stringResource(it.label) }
    val widest = names.maxOf { measurer.measure(it, Type.tiny).size.width }
    val item = @Composable { t: Tab, m: Modifier, room: Dp ->
        val on = t == chosen
        val size = Type.tiny.fontSize * minOf(1f, with(LocalDensity.current) { room.toPx() } / widest)
        Column(
            m.heightIn(min = 60.dp).selectable(on, role = Role.Tab) {
                // From a page below a tab back to the tab itself. If it is one step, it goes like the back key: the page may ask first.
                if (on && keys != null && nav.previousBackStackEntry?.destination?.route == t.route) keys.onBackPressed()
                else {
                    // Every tab can open this page. Kept with its tab, it would come up again instead of the tab.
                    if (nav.currentDestination?.route == Routes.PRO) nav.popBackStack()
                    if (!on || !nav.popBackStack(t.route, false)) nav.navigate(t.route) { popUpTo(Routes.HOME) { saveState = true }; launchSingleTop = true; restoreState = true }
                }
            }.padding(vertical = Space.s),
            Arrangement.spacedBy(Space.xs, Alignment.CenterVertically), Alignment.CenterHorizontally,
        ) {
            Icon(t.icon, null, tint = if (on) p.accentInk else p.faint)
            Text(stringResource(t.label), style = Type.tiny.copy(fontSize = size), color = if (on) p.accentInk else p.quiet, maxLines = 1, softWrap = false)
        }
    }
    if (rail) Column(
        Modifier.fillMaxHeight().background(p.panel).windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Start + WindowInsetsSides.Vertical))
            .width(RAIL).selectableGroup(),
        Arrangement.spacedBy(Space.s, Alignment.CenterVertically), Alignment.CenterHorizontally,
    ) { for (t in Tab.entries) item(t, Modifier.fillMaxWidth(), RAIL - 8.dp) }
    else BoxWithConstraints(Modifier.fillMaxWidth().background(p.panel).windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Bottom))) {
        val part = maxWidth / Tab.entries.size
        Row(Modifier.selectableGroup(), verticalAlignment = Alignment.CenterVertically) { for (t in Tab.entries) item(t, Modifier.weight(1f), part - 4.dp) }
    }
}

private val RAIL = 104.dp

@Composable
private fun Graph(deps: UiDeps, nav: NavHostController, night: Boolean, onDestination: (String?) -> Unit) {
    val go: (String) -> Unit = { nav.navigate(it) { launchSingleTop = true } }
    val back: () -> Unit = { nav.popBackStack() }
    val id = listOf(navArgument("id") { type = NavType.LongType })
    NavHost(nav, Routes.HOME, Modifier.fillMaxSize()) {
        composable(Routes.HOME) { HomeScreen(deps, night, onDestination, go) }
        composable(Routes.TRIPS) { TripsScreen(deps, go) }
        composable("trip/{id}", id) { TripScreen(deps, it.arguments!!.getLong("id"), go, back) }
        composable(Routes.REPLAY, id) { ReplayScreen(deps, it.arguments!!.getLong("id"), night, go, back) }
        composable(Routes.LOGBOOK) { LogbookScreen(deps, go, back) }
        composable(Routes.PRACTICE) { PracticeScreen(deps, go, back) }
        composable(Routes.CAR) { CarScreen(deps, go) }
        composable("caredit/{id}", id) { CarEditScreen(deps, it.arguments!!.getLong("id"), night, go, back) }
        composable("fillup/{id}", id) { FillUpScreen(deps, it.arguments!!.getLong("id"), back) }
        composable(Routes.SETTINGS) { SettingsScreen(deps, go) }
        composable(Routes.WARNINGS) { WarningSettingsScreen(deps, back) }
        composable(Routes.PRO) { ProScreen(deps, back) }
        composable(Routes.PRIVACY) { PrivacyScreen(deps, go, back) }
        composable(Routes.LICENCES) { LicencesScreen(back) }
        composable(Routes.ABOUT) { AboutScreen(deps, go, back) }
        composable(Routes.CHIPS) { ChipsScreen(deps, back) }
        composable(Routes.INCIDENTS) { IncidentsScreen(deps, back) }
        composable(Routes.OFF_ROAD) { OffRoadNoticeScreen(deps, back) }
        composable(Routes.RECORDINGS) { RecordingsScreen(deps, back) }
        composable(Routes.SECOND_PHONE) { SecondPhoneScreen(deps, go, back) }
        composable(Routes.HEAD_UP) { ReceiverScreen(deps, back) }
        composable(Routes.ACCIDENTS) { AccidentsScreen(deps, go, back) }
        composable("accident/{id}/{first}", id) { AccidentScreen(deps, it.arguments!!.getLong("id"), AccidentStep.valueOf(it.arguments!!.getString("first")!!), back) }
    }
}

/** View model of the present page. [create] gets the state that survives the end of the process. */
@Composable
internal inline fun <reified M : ViewModel> milesModel(key: String? = null, crossinline create: (SavedStateHandle) -> M): M =
    viewModel(key = key, factory = viewModelFactory { initializer { create(createSavedStateHandle()) } })
