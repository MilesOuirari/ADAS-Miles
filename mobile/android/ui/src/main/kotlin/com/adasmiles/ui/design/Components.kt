package com.adasmiles.ui.design

import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R

// Pages

/**
 * A page that scrolls as a whole: title, content in one readable column, and optionally something that stays at the
 * bottom. Pages with long lists build their own.
 */
@Composable
fun Page(
    title: String, onBack: (() -> Unit)? = null, actions: @Composable RowScope.() -> Unit = {},
    bottom: (@Composable ColumnScope.() -> Unit)? = null, content: @Composable ColumnScope.() -> Unit,
) = Column(Modifier.fillMaxSize().sky().imePadding(), horizontalAlignment = Alignment.CenterHorizontally) {
    PageBar(title, onBack, actions)
    val scroll = rememberScrollState()
    Column(
        Modifier.weight(1f).fillMaxWidth().softEdges(scroll).verticalScroll(scroll).windowInsetsPadding(sideInsets()), horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Column(Modifier.widthIn(max = Space.column).fillMaxWidth().padding(horizontal = Space.page).padding(top = Space.s, bottom = Space.xxl), content = content)
    }
    if (bottom != null) Column(
        Modifier.windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Bottom))
            .widthIn(max = Space.column).fillMaxWidth().padding(horizontal = Space.page, vertical = Space.m),
        content = bottom,
    )
}

@Composable
fun sideInsets() = WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal)

@Composable
fun PageBar(title: String, onBack: (() -> Unit)?, actions: @Composable RowScope.() -> Unit = {}) = Row(
    Modifier.windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Top))
        .widthIn(max = Space.column).fillMaxWidth().padding(start = if (onBack == null) Space.page else Space.s, end = Space.s).heightIn(min = 72.dp),
    verticalAlignment = Alignment.CenterVertically,
) {
    if (onBack != null) IconButton(Icons.back, stringResource(R.string.back), onBack)
    Text(title, Modifier.weight(1f).padding(vertical = Space.s).semantics { heading() }, style = Type.title)
    actions()
}

/** Starts a group of rows. */
@Composable
fun Section(title: String, modifier: Modifier = Modifier, trailing: (@Composable () -> Unit)? = null) = Row(
    modifier.fillMaxWidth().padding(top = Space.xl, bottom = Space.xs), verticalAlignment = Alignment.CenterVertically,
) {
    Text(title, Modifier.weight(1f).semantics { heading() }, style = Type.heading)
    trailing?.invoke()
}

@Composable
fun Hairline(modifier: Modifier = Modifier) = Spacer(modifier.fillMaxWidth().height(Space.hair).background(Miles.colors.line))

@Composable
fun Hint(text: String, modifier: Modifier = Modifier, color: Color = Miles.colors.quiet) = Text(text, modifier, style = Type.small, color = color)

/** Short facts beside each other. They are spoken together, and a line only ends between two of them. */
@Composable
fun Facts(vararg facts: String?, modifier: Modifier = Modifier) = FlowRow(modifier.semantics(mergeDescendants = true) {}, Arrangement.spacedBy(Space.l)) {
    for (fact in facts) if (fact != null) Hint(fact)
}

@Composable
fun Gap(size: Dp) = Spacer(Modifier.size(size))

// Buttons

@Composable
fun IconButton(icon: ImageVector, label: String, onClick: () -> Unit, modifier: Modifier = Modifier, tint: Color = Miles.colors.ink, enabled: Boolean = true) = Box(
    modifier.size(Space.touch).clip(CircleShape).clickable(enabled, onClickLabel = label, role = Role.Button, onClick = onClick), contentAlignment = Alignment.Center,
) { Icon(icon, label, tint = if (enabled) tint else Miles.colors.outline) }

enum class ButtonKind { MAIN, PLAIN, DANGER }

@Composable
fun Button(
    text: String, onClick: () -> Unit, modifier: Modifier = Modifier, kind: ButtonKind = ButtonKind.MAIN, icon: ImageVector? = null,
    enabled: Boolean = true, minHeight: Dp = 56.dp,
) {
    val p = Miles.colors
    val fill = when { !enabled -> p.panelHigh; kind == ButtonKind.MAIN -> p.accent; kind == ButtonKind.DANGER -> p.alarm; else -> p.panel }
    val ink = when { !enabled -> p.faint; kind == ButtonKind.MAIN -> p.onAccent; kind == ButtonKind.DANGER -> p.onAlarm; else -> p.ink }
    Row(
        modifier.heightIn(min = minHeight).clip(Shapes.control).background(fill)
            .then(if (kind == ButtonKind.PLAIN) Modifier.border(Space.hair, p.outline.copy(alpha = if (enabled) 1f else 0.4f), Shapes.control) else Modifier)
            .clickable(enabled, role = Role.Button, onClick = onClick).padding(horizontal = Space.l, vertical = Space.m),
        horizontalArrangement = Arrangement.spacedBy(Space.m, Alignment.CenterHorizontally), verticalAlignment = Alignment.CenterVertically,
    ) {
        if (icon != null) Icon(icon, null, tint = ink)
        Text(text, style = Type.strong, color = ink, textAlign = TextAlign.Center)
    }
}

/** An action inside of text and lists. */
@Composable
fun TextButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, color: Color = Miles.colors.accentInk) = Box(
    modifier.heightIn(min = Space.touch).widthIn(min = Space.touch).clip(Shapes.control).clickable(role = Role.Button, onClick = onClick).padding(horizontal = Space.s),
    contentAlignment = Alignment.Center,
) { Text(text, style = Type.strong, color = color) }

// Rows

/** One line of a list. Rows are separated by hairlines, not by boxes. */
@Composable
fun ListRow(
    title: String, modifier: Modifier = Modifier, detail: String? = null, icon: ImageVector? = null, iconTint: Color = Miles.colors.quiet,
    onClick: (() -> Unit)? = null, last: Boolean = false, trailing: @Composable (RowScope.() -> Unit)? = null,
) = Column(modifier) {
    Row(
        Modifier.fillMaxWidth().then(if (onClick != null) Modifier.clickable(role = Role.Button, onClick = onClick) else Modifier)
            .heightIn(min = 60.dp).padding(vertical = Space.m),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(Space.l),
    ) {
        if (icon != null) Icon(icon, null, tint = iconTint)
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(title, style = Type.body)
            if (detail != null) Hint(detail)
        }
        if (trailing != null) trailing() else if (onClick != null) Icon(Icons.next, null, tint = Miles.colors.faint)
    }
    if (!last) Hairline()
}

@Composable
fun SwitchRow(
    title: String, checked: Boolean, onChange: (Boolean) -> Unit, modifier: Modifier = Modifier, detail: String? = null, enabled: Boolean = true, last: Boolean = false,
) = Column(modifier) {
    Row(
        Modifier.fillMaxWidth().toggleable(checked, enabled = enabled, role = Role.Switch, onValueChange = onChange).heightIn(min = 60.dp).padding(vertical = Space.m),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(Space.l),
    ) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(title, style = Type.body, color = if (enabled) Miles.colors.ink else Miles.colors.faint)
            if (detail != null) Hint(detail)
        }
        SwitchMark(checked, enabled)
    }
    if (!last) Hairline()
}

/** State is shown by place, colour and a tick, so it does not depend on colour vision. */
@Composable
private fun SwitchMark(on: Boolean, enabled: Boolean) {
    val p = Miles.colors
    val track by animateColorAsState(if (on && enabled) p.accent else if (on) p.panelHigh else Color.Transparent, Motion.quick(), label = "track")
    Row(
        Modifier.size(54.dp, 32.dp).clip(CircleShape).background(track).border(1.5.dp, if (on && enabled) p.accent else p.outline, CircleShape).padding(4.dp),
        horizontalArrangement = if (on) Arrangement.End else Arrangement.Start, verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.size(24.dp).clip(CircleShape).background(if (on && enabled) p.onAccent else p.outline), contentAlignment = Alignment.Center) {
            if (on) Icon(Icons.check, null, Modifier.size(16.dp), tint = if (enabled) p.accent else p.panel)
        }
    }
}

/** One of a few choices. Falls into several lines when the text is large. */
@Composable
fun <T> Choice(options: List<T>, chosen: T, label: @Composable (T) -> String, onChoose: (T) -> Unit, modifier: Modifier = Modifier, scrolls: Boolean = false) {
    val p = Miles.colors
    val item = @Composable { o: T, m: Modifier ->
        val on = o == chosen
        Box(
            m.heightIn(min = Space.touch).widthIn(min = Space.touch).clip(Shapes.control).background(if (on) p.accent else p.panel)
                .border(Space.hair, if (on) p.accent else p.outline, Shapes.control)
                .selectable(on, role = Role.RadioButton) { onChoose(o) }.padding(horizontal = Space.m, vertical = Space.s),
            contentAlignment = Alignment.Center,
        ) { Text(label(o), style = if (on) Type.small.copy(fontWeight = FontWeight.SemiBold) else Type.small, color = if (on) p.onAccent else p.ink, textAlign = TextAlign.Center) }
    }
    if (scrolls) {
        val scroll = rememberScrollState()
        Row(modifier.softEdges(scroll, vertical = false).horizontalScroll(scroll).selectableGroup(), horizontalArrangement = Arrangement.spacedBy(Space.s)) { for (o in options) item(o, Modifier) }
    } else FlowRow(
        modifier.fillMaxWidth().selectableGroup(), horizontalArrangement = Arrangement.spacedBy(Space.s), verticalArrangement = Arrangement.spacedBy(Space.s),
    ) { for (o in options) item(o, Modifier) }
}

// Fields

@Composable
fun Field(
    value: String, onChange: (String) -> Unit, label: String, modifier: Modifier = Modifier, suffix: String? = null, hint: String? = null,
    error: String? = null, number: Boolean = false, lines: Int = 1, options: KeyboardOptions = KeyboardOptions.Default,
) {
    val p = Miles.colors
    OutlinedTextField(
        value, { onChange(if (lines == 1) it.replace("\n", " ") else it) }, modifier.fillMaxWidth(), label = { Text(label) }, textStyle = Type.body,
        suffix = suffix?.let { { Text(it, color = p.quiet) } }, isError = error != null,
        supportingText = (error ?: hint)?.let { { Text(it, style = Type.small) } }, singleLine = lines == 1, minLines = lines,
        keyboardOptions = if (number) options.copy(keyboardType = KeyboardType.Decimal) else options, shape = Shapes.control,
        colors = OutlinedTextFieldDefaults.colors(
            focusedContainerColor = p.panel, unfocusedContainerColor = p.panel, errorContainerColor = p.panel,
            unfocusedBorderColor = p.outline, focusedBorderColor = p.accentInk, unfocusedLabelColor = p.quiet, unfocusedSupportingTextColor = p.quiet, focusedSupportingTextColor = p.quiet,
        ),
    )
}

// Steps

/** Progress as the lane markings of a road: one dash per step. */
@Composable
fun Lane(index: Int, count: Int, modifier: Modifier = Modifier) {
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

/** One thing to know, with its picture. */
@Composable
fun Point(icon: ImageVector, text: Int) = Row(Modifier.fillMaxWidth().padding(vertical = Space.m), Arrangement.spacedBy(Space.l)) {
    Icon(icon, null, Modifier.size(28.dp), tint = Miles.colors.accentInk)
    Text(stringResource(text), Modifier.weight(1f))
}

// Values

/** A value with its name below. The number is what the eye looks for, so it comes first. */
@Composable
fun Figure(value: Measure, name: String, modifier: Modifier = Modifier, color: Color = Miles.colors.ink) =
    Column(modifier.semantics(mergeDescendants = true) {}, verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Row(horizontalArrangement = Arrangement.spacedBy(Space.xs)) {
            Text(value.number, Modifier.alignByBaseline(), style = Type.value, color = color, maxLines = 1)
            if (value.unit.isNotEmpty()) Text(value.unit, Modifier.alignByBaseline(), style = Type.small, color = Miles.colors.quiet, maxLines = 1, softWrap = false)
        }
        Hint(name)
    }

/** Figures in two columns of equal width, below each other when the text is large. */
@Composable
fun Figures(vararg items: Pair<Measure, String>, modifier: Modifier = Modifier) = Column(modifier.fillMaxWidth(), Arrangement.spacedBy(Space.l)) {
    if (largeText()) for ((v, n) in items) Figure(v, n)
    else for (row in items.toList().chunked(2)) Row(horizontalArrangement = Arrangement.spacedBy(Space.l)) {
        for ((v, n) in row) Figure(v, n, Modifier.weight(1f))
        if (row.size == 1) Spacer(Modifier.weight(1f))
    }
}

/** The driver has chosen letters so large that things side by side on a phone would break their words. */
@Composable
fun largeText(): Boolean = LocalDensity.current.fontScale > 1.4f

// Notes

enum class NoteKind { INFO, CAUTION }

/** Something the driver should know, with at most one thing to do about it. */
@Composable
fun Note(text: String, modifier: Modifier = Modifier, title: String? = null, kind: NoteKind = NoteKind.INFO, icon: ImageVector = if (kind == NoteKind.INFO) Icons.info else Icons.warning, action: String? = null, onAction: () -> Unit = {}) {
    val p = Miles.colors
    Row(
        modifier.fillMaxWidth().clip(Shapes.control).background(p.panel).padding(start = Space.l, end = Space.l, top = Space.m, bottom = if (action == null) Space.m else 0.dp),
        horizontalArrangement = Arrangement.spacedBy(Space.m),
    ) {
        Icon(icon, null, tint = if (kind == NoteKind.CAUTION) p.cautionInk else p.accentInk)
        Column(Modifier.weight(1f)) {
            if (title != null) Text(title, style = Type.strong)
            Text(text, Modifier.padding(vertical = 1.dp), style = Type.small, color = if (title != null) p.quiet else p.ink)
            // Its words begin below the text of the note.
            if (action != null) TextButton(action, onAction, Modifier.offset(x = -Space.s))
        }
    }
}

/** Shown when a list is empty: what will be here and how it gets there. */
@Composable
fun Empty(icon: ImageVector, title: String, text: String, modifier: Modifier = Modifier, action: String? = null, onAction: () -> Unit = {}) =
    Column(modifier.fillMaxWidth().padding(vertical = Space.xxl), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(Space.m)) {
        Icon(icon, null, Modifier.size(44.dp), tint = Miles.colors.faint)
        Text(title, style = Type.heading, textAlign = TextAlign.Center)
        Hint(text, Modifier.widthIn(max = 360.dp).semantics { liveRegion = LiveRegionMode.Polite })
        if (action != null) Button(action, onAction, kind = ButtonKind.PLAIN)
    }

/** A question before something that cannot be undone. The harmless answer comes first and is the larger target. */
@Composable
fun Confirm(
    title: String, text: String, action: String, onConfirm: () -> Unit, onDismiss: () -> Unit, danger: Boolean = true,
    /** The other answer, where it is more than leaving everything as it is. */ other: String = stringResource(R.string.cancel), onOther: () -> Unit = onDismiss,
) = AlertDialog(
    onDismissRequest = onDismiss, title = { Text(title) }, text = { Text(text, style = Type.body) }, shape = Shapes.panel,
    confirmButton = { TextButton(action, onConfirm, color = if (danger) Miles.colors.alarmInk else Miles.colors.accentInk) },
    dismissButton = { TextButton(other, onOther) },
)

/** Nothing was shared, because the file for it could not be written. */
@Composable
fun ShareFailed(onSeen: () -> Unit) = AlertDialog(
    onSeen, confirmButton = { TextButton(stringResource(R.string.ok), onSeen) }, title = { Text(stringResource(R.string.share_failed)) },
    text = { Text(stringResource(R.string.share_failed_text), style = Type.body) }, shape = Shapes.panel,
)

/** The phone is full: what the driver just wanted to store or delete stays as it was. */
@Composable
fun NoRoom(onSeen: () -> Unit) = AlertDialog(
    onSeen, confirmButton = { TextButton(stringResource(R.string.ok), onSeen) }, title = { Text(stringResource(R.string.no_room)) },
    text = { Text(stringResource(R.string.no_room_text), style = Type.body) }, shape = Shapes.panel,
)

/** Share of a whole as a thin line. */
@Composable
fun Meter(share: Float, modifier: Modifier = Modifier, color: Color = Miles.colors.accentInk, height: Dp = 6.dp) {
    val rest = Miles.colors.line
    Canvas(modifier.fillMaxWidth().height(height)) {
        val r = size.height / 2
        val rtl = layoutDirection == LayoutDirection.Rtl
        fun x(v: Float) = if (rtl) size.width - v else v
        drawLine(rest, Offset(x(r), r), Offset(x(size.width - r), r), size.height, StrokeCap.Round)
        val s = share.coerceIn(0f, 1f)
        if (s > 0) drawLine(color, Offset(x(r), r), Offset(x(r + (size.width - 2 * r) * s), r), size.height, StrokeCap.Round)
    }
}
