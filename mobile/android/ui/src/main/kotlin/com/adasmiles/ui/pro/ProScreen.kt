package com.adasmiles.ui.pro

import androidx.activity.compose.LocalActivity
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.PurchaseResult
import com.adasmiles.ui.R
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hairline
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Shapes
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.design.largeText
import com.adasmiles.ui.milesModel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.launch

/** Present plan in one line. */
@Composable
fun planText(s: ProStatus): String = when (s.kind) {
    ProKind.TRIAL -> pluralStringResource(R.plurals.plan_trial, s.daysLeft, s.daysLeft)
    ProKind.FREE -> stringResource(R.string.plan_free)
    ProKind.SUBSCRIBED -> stringResource(R.string.plan_subscribed)
    ProKind.PASS -> pluralStringResource(R.plurals.plan_pass, s.daysLeft, s.daysLeft)
    ProKind.UNKNOWN -> stringResource(R.string.plan_unknown)
}

/** Shown once on a page where features would be: says what they do and leads to the comparison. Never while driving. */
@Composable
fun Locked(vararg features: ProFeature, onCompare: () -> Unit) = Row(
    Modifier.fillMaxWidth().padding(vertical = Space.s).clip(Shapes.control).background(Miles.colors.panel).padding(start = Space.l, end = Space.l, top = Space.m), Arrangement.spacedBy(Space.m),
) {
    Icon(Icons.lock, null, Modifier.size(24.dp), tint = Miles.colors.quiet)
    Column(Modifier.weight(1f)) {
        for (f in features) {
            Text(stringResource(f.title), style = Type.strong)
            Hint(stringResource(f.about), Modifier.padding(bottom = Space.s))
        }
        TextButton(stringResource(R.string.pro_compare), onCompare, Modifier.offset(x = -Space.s))
    }
}

private val ProFeature.title: Int
    get() = when (this) {
        ProFeature.SPEED_LIMITS -> R.string.pro_limits
        ProFeature.TRIP_COST -> R.string.pro_cost
        ProFeature.REPLAY -> R.string.pro_replay
        ProFeature.LOGBOOK_EXPORT -> R.string.pro_logbook
        ProFeature.HEAD_UP -> R.string.pro_headup
        ProFeature.COACH -> R.string.pro_coach
        ProFeature.PAINTS -> R.string.pro_paints
        ProFeature.CLOSING_IN_PREDICTION -> R.string.free_warnings
    }

private val ProFeature.about: Int
    get() = when (this) {
        ProFeature.SPEED_LIMITS -> R.string.pro_limits_text
        ProFeature.TRIP_COST -> R.string.pro_cost_text
        ProFeature.REPLAY -> R.string.pro_replay_text
        ProFeature.LOGBOOK_EXPORT -> R.string.pro_logbook_text
        ProFeature.HEAD_UP -> R.string.pro_headup_text
        ProFeature.COACH -> R.string.pro_coach_text
        ProFeature.PAINTS -> R.string.pro_paints_text
        ProFeature.CLOSING_IN_PREDICTION -> R.string.free_warnings_text
    }

/** Compared on the page. A feature appears here only once the app really has it. */
internal val COMPARED = listOf(ProFeature.SPEED_LIMITS, ProFeature.TRIP_COST, ProFeature.REPLAY, ProFeature.LOGBOOK_EXPORT, ProFeature.HEAD_UP, ProFeature.COACH, ProFeature.PAINTS)

class ProViewModel(private val deps: UiDeps) : ViewModel() {
    enum class Outcome { PENDING, UNAVAILABLE, FAILED, RESTORED, NOTHING_TO_RESTORE }
    val busy: StateFlow<Boolean> get() = busyFlow
    private val busyFlow = MutableStateFlow(false)
    val outcome: StateFlow<Outcome?> get() = outcomeFlow
    private val outcomeFlow = MutableStateFlow<Outcome?>(null)

    fun buy(activity: Any, offer: ProOffer) = work {
        when (deps.pro.buy(activity, offer)) {
            // The new plan shows on the page by itself; whoever cancelled knows it.
            PurchaseResult.DONE, PurchaseResult.CANCELLED -> null
            PurchaseResult.PENDING -> Outcome.PENDING
            PurchaseResult.UNAVAILABLE -> Outcome.UNAVAILABLE
            PurchaseResult.FAILED -> Outcome.FAILED
        }
    }

    fun restore() = work { if (deps.pro.restore()) Outcome.RESTORED else Outcome.NOTHING_TO_RESTORE }

    private fun work(job: suspend () -> Outcome?) {
        if (busyFlow.value) return
        busyFlow.value = true
        outcomeFlow.value = null
        viewModelScope.launch { try { outcomeFlow.value = job() } finally { busyFlow.value = false } }
    }
}

/** What is free, what is not and what it costs. The free part comes first and is as easy to choose. */
@Composable
fun ProScreen(deps: UiDeps, back: () -> Unit) {
    val model = milesModel { ProViewModel(deps) }
    val status by deps.pro.status.collectAsStateWithLifecycle()
    val prices by deps.pro.prices.collectAsStateWithLifecycle()
    val busy by model.busy.collectAsStateWithLifecycle()
    val outcome by model.outcome.collectAsStateWithLifecycle()
    val activity = LocalActivity.current
    val p = Miles.colors
    Page(stringResource(R.string.pro), back) {
        Text(planText(status), style = Type.heading)
        Text(
            stringResource(
                when (status.kind) {
                    ProKind.TRIAL -> R.string.plan_trial_text
                    ProKind.FREE -> R.string.plan_free_text
                    ProKind.SUBSCRIBED -> R.string.plan_subscribed_text
                    ProKind.PASS -> R.string.plan_pass_text
                    ProKind.UNKNOWN -> R.string.plan_unknown_text
                },
            ), Modifier.padding(top = Space.s), color = p.quiet,
        )
        outcome?.let {
            Gap(Space.l)
            Note(
                stringResource(
                    when (it) {
                        ProViewModel.Outcome.PENDING -> R.string.buy_pending
                        ProViewModel.Outcome.UNAVAILABLE -> R.string.buy_unavailable
                        ProViewModel.Outcome.FAILED -> R.string.buy_failed
                        ProViewModel.Outcome.RESTORED -> R.string.restore_done
                        ProViewModel.Outcome.NOTHING_TO_RESTORE -> R.string.restore_nothing
                    },
                ), kind = if (it == ProViewModel.Outcome.RESTORED || it == ProViewModel.Outcome.PENDING) NoteKind.INFO else NoteKind.CAUTION,
            )
        }

        Row(Modifier.fillMaxWidth().padding(top = Space.xl, bottom = Space.s), verticalAlignment = Alignment.CenterVertically) {
            Text(stringResource(R.string.compare), Modifier.weight(1f).semantics { heading() }, style = Type.heading)
            if (!largeText()) for (x in listOf(R.string.compare_free, R.string.compare_pro))
                Text(stringResource(x), Modifier.width(COLUMN).clearAndSetSemantics {}, style = Type.small, color = p.quiet, textAlign = TextAlign.Center)
        }
        for ((title, text) in listOf(R.string.free_view to R.string.free_view_text, R.string.free_warnings to R.string.free_warnings_text, R.string.free_trips to R.string.free_trips_text)) Compared(title, text, free = true)
        for (f in COMPARED) Compared(f.title, f.about, free = false, last = f == COMPARED.last())

        if (status.kind != ProKind.SUBSCRIBED) {
            Section(stringResource(R.string.prices))
            Hint(stringResource(R.string.prices_text), Modifier.padding(vertical = Space.s))
            if (prices.isEmpty()) Note(stringResource(R.string.prices_none))
            else if (activity != null) for (x in prices.sortedBy { it.offer }) Offer(x.offer, x.price, !busy) { model.buy(activity, x.offer) }
        }
        Gap(Space.l)
        Button(stringResource(R.string.restore), model::restore, Modifier.fillMaxWidth(), ButtonKind.PLAIN, enabled = !busy)
        if (status.kind == ProKind.SUBSCRIBED) { Gap(Space.m); Button(stringResource(R.string.manage), { deps.system.open(SystemPage.SUBSCRIPTIONS) }, Modifier.fillMaxWidth(), ButtonKind.PLAIN) }
    }
}

private val COLUMN = 56.dp

/** One line of the comparison. With large text the two marks stand below the words, each with its name. */
@Composable
private fun Compared(title: Int, text: Int, free: Boolean, last: Boolean = false) {
    val spoken = stringResource(if (free) R.string.in_both else R.string.only_in_pro)
    val mark = @Composable { on: Boolean -> Icon(if (on) Icons.check else Icons.close, null, Modifier.size(22.dp), tint = if (on) Miles.colors.accentInk else Miles.colors.faint) }
    val words = @Composable { m: Modifier -> Column(m) { Text(stringResource(title)); Hint(stringResource(text)) } }
    if (largeText()) Column(Modifier.fillMaxWidth().padding(vertical = Space.m).semantics(mergeDescendants = true) { stateDescription = spoken }, Arrangement.spacedBy(Space.s)) {
        words(Modifier)
        Row(Modifier.clearAndSetSemantics {}, Arrangement.spacedBy(Space.xl)) {
            for ((name, on) in listOf(R.string.compare_free to free, R.string.compare_pro to true)) Row(horizontalArrangement = Arrangement.spacedBy(Space.s), verticalAlignment = Alignment.CenterVertically) { mark(on); Hint(stringResource(name)) }
        }
    } else Row(Modifier.fillMaxWidth().padding(vertical = Space.m).semantics(mergeDescendants = true) { stateDescription = spoken }, verticalAlignment = Alignment.CenterVertically) {
        words(Modifier.weight(1f))
        for (on in listOf(free, true)) Box(Modifier.width(COLUMN), Alignment.Center) { mark(on) }
    }
    if (!last) Hairline()
}

@Composable
private fun Offer(offer: ProOffer, price: String, enabled: Boolean, onBuy: () -> Unit) = Column(
    Modifier.fillMaxWidth().padding(vertical = Space.s).clip(Shapes.panel).border(1.dp, Miles.colors.outline, Shapes.panel).padding(Space.l),
) {
    val (name, terms) = when (offer) {
        ProOffer.MONTHLY -> R.string.offer_month to R.string.offer_month_text
        ProOffer.YEARLY -> R.string.offer_year to R.string.offer_year_text
        ProOffer.HOLIDAY_PASS -> R.string.offer_pass to R.string.offer_pass_text
    }
    Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(Space.m), Alignment.CenterVertically) {
        Text(stringResource(name), Modifier.weight(1f), style = Type.strong)
        Text(price, style = Type.strong)
    }
    Hint(stringResource(terms), Modifier.padding(top = Space.xs, bottom = Space.m))
    Button(stringResource(R.string.offer_buy, stringResource(name), price), onBuy, Modifier.fillMaxWidth(), ButtonKind.PLAIN, enabled = enabled)
}
