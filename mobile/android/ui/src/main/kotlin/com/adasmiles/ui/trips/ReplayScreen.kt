package com.adasmiles.ui.trips

import androidx.compose.animation.core.withInfiniteAnimationFrameNanos
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.setProgress
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ViewMode
import com.adasmiles.ui.Covered
import com.adasmiles.ui.R
import com.adasmiles.ui.ReplayMoment
import com.adasmiles.ui.Routes
import com.adasmiles.ui.Scene
import com.adasmiles.ui.SceneLook
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Choice
import com.adasmiles.ui.design.Empty
import com.adasmiles.ui.design.IconButton
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.drive.DriveScale
import com.adasmiles.ui.drive.DriveUiMaker
import com.adasmiles.ui.drive.GapLine
import com.adasmiles.ui.drive.Message
import com.adasmiles.ui.drive.MessageBand
import com.adasmiles.ui.drive.Sign
import com.adasmiles.ui.drive.Speed
import com.adasmiles.ui.format
import com.adasmiles.ui.milesModel
import com.adasmiles.ui.pro.Locked

/** The trip once more in 3D, exactly as the display showed it. */
@Composable
fun ReplayScreen(deps: UiDeps, id: Long, night: Boolean, go: (String) -> Unit, back: () -> Unit) {
    val pro by deps.pro.status.collectAsStateWithLifecycle()
    if (!pro.has(ProFeature.REPLAY)) { Page(stringResource(R.string.trip_replay), back) { Locked(ProFeature.REPLAY) { go(Routes.PRO) } }; return }
    val model = milesModel("replay$id") { ReplayViewModel(deps, it, id) }
    val state by model.state.collectAsStateWithLifecycle()
    val ready = when (val s = state) {
        ReplayViewModel.State.Loading -> { Page(stringResource(R.string.trip_replay), back) {}; return }
        ReplayViewModel.State.Missing -> { Page(stringResource(R.string.trip_replay), back) { Empty(Icons.replay, stringResource(R.string.replay_missing), stringResource(R.string.replay_missing_text)) }; return }
        is ReplayViewModel.State.Ready -> s
    }
    val playing by model.playing.collectAsStateWithLifecycle()
    LaunchedEffect(playing) {
        var last = withInfiniteAnimationFrameNanos { it }
        while (playing) withInfiniteAnimationFrameNanos { model.tick((it - last) * 1e-9); last = it }
    }
    val reading by model.reading.collectAsStateWithLifecycle()
    val settings by deps.settings.settings.collectAsStateWithLifecycle()
    val car by deps.cars.active.collectAsStateWithLifecycle()
    val f = format
    val maker = remember { DriveUiMaker() }
    val ui = remember(reading, settings, pro, f) { maker.make(DriveState(DrivePhase.DRIVING, reading), settings, pro, car, f) }
    val scene = remember(ready) { Scene.Recorded(ready.replay) { model.seconds } }

    BoxWithConstraints(Modifier.fillMaxSize().background(Miles.colors.skyLow)) {
        val p = Miles.colors
        val wide = maxWidth > maxHeight
        val s = DriveScale.of(maxWidth, maxHeight)
        // The road stays between the numbers and the controls, whatever their size. Trucks far ahead rise above it a little.
        var numbers by remember { mutableStateOf(IntSize.Zero) }
        var controls by remember { mutableStateOf(IntSize.Zero) }
        val bottom = controls.height.toFloat() / constraints.maxHeight
        val direction = LocalLayoutDirection.current
        val edges = WindowInsets.safeDrawing
        val side = { inset: Int -> (numbers.width + inset).toFloat() / constraints.maxWidth }
        val covered = with(LocalDensity.current) {
            // Room for a warning is always kept, so that the scene does not jump when one appears.
            val sky = (edges.getTop(this) + s.dp(60).toPx()) / constraints.maxHeight
            when {
                !wide -> Covered(top = numbers.height.toFloat() / constraints.maxHeight + 0.045f, bottom = bottom)
                direction == LayoutDirection.Rtl -> Covered(top = sky, right = side(edges.getRight(this, direction)), bottom = bottom)
                else -> Covered(top = sky, left = side(edges.getLeft(this, direction)), bottom = bottom)
            }
        }
        deps.views.Scene(scene, SceneLook(if (settings.view == ViewMode.CAMERA) ViewMode.CHASE else settings.view, night, car.paint, surroundings = settings.surroundings, covered = covered), Modifier.fillMaxSize())
        Box(Modifier.fillMaxSize().background(Brush.verticalGradient(0f to p.scrim.copy(alpha = 0.7f), 0.3f to p.scrim.copy(alpha = 0f), 0.6f to p.scrim.copy(alpha = 0f), 0.82f to p.scrim.copy(alpha = 0.85f))))
        Column(Modifier.fillMaxSize(), Arrangement.SpaceBetween) {
            Column(Modifier.then(if (wide) Modifier else Modifier.onSizeChanged { numbers = it }).windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Top))) {
                Row(Modifier.fillMaxWidth().padding(horizontal = Space.s, vertical = Space.xs), verticalAlignment = Alignment.CenterVertically) {
                    IconButton(Icons.back, stringResource(R.string.back), back)
                    Text(stringResource(R.string.trip_replay), Modifier.weight(1f), style = Type.heading)
                }
                FixedText {
                    val size = if (wide) Modifier.onSizeChanged { numbers = it }.padding(horizontal = Space.page).width(s.dp(290)) else Modifier.padding(horizontal = Space.page).fillMaxWidth()
                    Column(size, Arrangement.spacedBy(s.dp(12))) {
                        Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween, Alignment.CenterVertically) {
                            Speed(ui, s.digits(if (wide) 84 else 104))
                            if (ui.sign != null) Sign(ui.sign, s.dp(if (wide) 60 else 76))
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(s.dp(24)), verticalAlignment = Alignment.CenterVertically) {
                            Text(f.speedUnit, style = Type.drive(s.text(22)), color = p.quiet)
                            if (ui.gap != null) GapLine(ui.gap, s)
                        }
                    }
                }
            }
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                if (!wide) FixedText { Alert(ui.message, s) }
                Controls(
                    model, ready.replay.length, ReplayViewModel.marks(ready.replay.moments), playing, wide,
                    Modifier.onSizeChanged { controls = it }.windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Bottom)),
                )
            }
        }
        // In a low window only the sky above the road is free.
        if (wide) Box(
            Modifier.fillMaxSize().windowInsetsPadding(edges).padding(start = with(LocalDensity.current) { numbers.width.toDp() }, end = Space.page).padding(top = Space.xs), Alignment.TopCenter,
        ) { FixedText { Alert(ui.message, s) } }
    }
}

/** Like on the drive screen: size follows the window. */
@Composable
private fun FixedText(content: @Composable () -> Unit) =
    CompositionLocalProvider(LocalDensity provides Density(LocalDensity.current.density, 1f), content = content)

/** In a replay nothing is urgent any more: the warning is named in a small band, where it does not cover the vehicle ahead. */
@Composable
private fun Alert(message: Message?, s: DriveScale) {
    val m = if (message is Message.Critical) Message.Caution(message.kind) else message
    if (m is Message.Caution || m is Message.PoorSight) MessageBand(m, DriveScale(0.75f * s.u))
}

@Composable
private fun Controls(model: ReplayViewModel, length: Double, marks: List<ReplayMoment>, playing: Boolean, wide: Boolean, modifier: Modifier) = Column(
    modifier.fillMaxWidth().padding(horizontal = Space.page).padding(bottom = Space.m), Arrangement.spacedBy(if (wide) Space.xs else Space.m),
) {
    val f = format
    val position by model.position.collectAsStateWithLifecycle()
    val rate by model.rate.collectAsStateWithLifecycle()
    Timeline(position, length, marks, model::seek)
    val times = @Composable { Text("${f.position(position)} / ${f.position(length)}", style = Type.small, color = Miles.colors.quiet) }
    val play = @Composable {
        IconButton(if (playing) Icons.pause else Icons.play, stringResource(if (playing) R.string.pause else R.string.play), model::playOrPause, Modifier.background(Miles.colors.accent, CircleShape), tint = Miles.colors.onAccent)
    }
    val rates = @Composable { m: Modifier -> Choice(ReplayViewModel.RATES, rate, { stringResource(R.string.replay_rate, it) }, model::setRate, m) }
    val next = @Composable { if (marks.isNotEmpty()) TextButton(stringResource(R.string.replay_next), model::nextMoment) }
    if (wide) Row(horizontalArrangement = Arrangement.spacedBy(Space.l), verticalAlignment = Alignment.CenterVertically) { play(); times(); rates(Modifier.weight(1f)); next() }
    else {
        FlowRow(Modifier.fillMaxWidth(), Arrangement.SpaceBetween, itemVerticalAlignment = Alignment.CenterVertically) {
            Row(horizontalArrangement = Arrangement.spacedBy(Space.l), verticalAlignment = Alignment.CenterVertically) { play(); times() }
            next()
        }
        rates(Modifier)
    }
}

@Composable
private fun Timeline(position: Double, length: Double, marks: List<ReplayMoment>, onSeek: (Double) -> Unit) {
    val p = Miles.colors
    val f = format
    val seek by rememberUpdatedState(onSeek)
    val label = stringResource(R.string.replay_position)
    val spoken = stringResource(R.string.replay_position_of, f.position(position), f.position(length))
    val share = (position / length).toFloat().coerceIn(0f, 1f)
    Canvas(
        Modifier.fillMaxWidth().height(Space.touch).semantics {
            contentDescription = label
            stateDescription = spoken
            progressBarRangeInfo = ProgressBarRangeInfo(share, 0f..1f)
            setProgress { seek(it * length); true }
        }.pointerInput(length) { detectTapGestures { seek((it.x / size.width).coerceIn(0f, 1f) * length) } }
            .pointerInput(length) { detectHorizontalDragGestures { c, _ -> seek((c.position.x / size.width).coerceIn(0f, 1f) * length); c.consume() } },
    ) {
        val r = 11.dp.toPx()
        val y = center.y
        fun x(v: Float) = r + (size.width - 2 * r) * v
        drawLine(p.outline, Offset(x(0f), y), Offset(x(1f), y), 4.dp.toPx(), StrokeCap.Round)
        drawLine(p.accentInk, Offset(x(0f), y), Offset(x(share), y), 4.dp.toPx(), StrokeCap.Round)
        // Longer marks for what was dangerous: the difference does not rest on the colour alone.
        for (m in marks) {
            val danger = m.kind == AlertKind.CLOSING_IN || m.kind == AlertKind.PERSON_AHEAD
            val at = x((m.seconds / length).toFloat().coerceIn(0f, 1f))
            val h = (if (danger) 13 else 8).dp.toPx()
            drawLine(p.skyTop, Offset(at, y - h), Offset(at, y + h), 7.dp.toPx(), StrokeCap.Round)
            drawLine(if (danger) p.alarmGlow else p.caution, Offset(at, y - h), Offset(at, y + h), 3.5.dp.toPx(), StrokeCap.Round)
        }
        drawCircle(p.skyTop, r + 2.dp.toPx(), Offset(x(share), y))
        drawCircle(p.ink, r, Offset(x(share), y))
    }
}
