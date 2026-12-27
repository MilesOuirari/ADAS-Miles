package com.adasmiles.drive.billing

import android.app.Activity
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.MutablePreferences
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.longPreferencesKey
import com.adasmiles.contracts.ProAccess
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProPrice
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.PurchaseResult
import com.adasmiles.trip.ProRules
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.io.IOException

/**
 * What the driver has bought. The store is asked at every start of the app; its last answer is
 * remembered so that Pro also works without a network, for as long as [ProRules.GRACE_DAYS] allows.
 */
internal class ProStore(
    private val memory: DataStore<Preferences>,
    private val store: Store,
    private val scope: CoroutineScope,
    private val clock: () -> Long = System::currentTimeMillis,
) : ProAccess {
    override val status: StateFlow<ProStatus> get() = statusFlow
    override val prices: StateFlow<List<ProPrice>> get() = pricesFlow
    private val statusFlow = MutableStateFlow(ProStatus())
    private val pricesFlow = MutableStateFlow(emptyList<ProPrice>())
    private val refreshing = Mutex()

    init { store.onChanged = { scope.launch { refresh() } } }

    /** At the start of the app and whenever it comes back to the screen. */
    suspend fun refresh(): Boolean {
        show()
        val known = refreshing.withLock { ask() }
        store.prices().takeIf { it.isNotEmpty() }?.let { pricesFlow.value = it }
        return known
    }

    override suspend fun restore(): Boolean = refresh() && memory.data.first().let { it[subscribed] == true || (it[passUntil] ?: 0) > clock() }

    override suspend fun buy(activity: Any, offer: ProOffer): PurchaseResult {
        val a = activity as? Activity ?: return PurchaseResult.FAILED
        val owned = store.owned() ?: return PurchaseResult.UNAVAILABLE
        // Only now, because the store does not sell it twice. Doing it as soon as the clock says so would cost a paid
        // pass whenever the clock is wrong for a moment.
        if (offer == ProOffer.HOLIDAY_PASS) for (o in owned) if (o.product == Product.HOLIDAY_PASS && o.paid && o.end <= clock()) store.useUp(o.token)
        val running = if (offer == ProOffer.HOLIDAY_PASS) null else owned.firstOrNull { it.product == Product.PRO && it.paid }?.token
        val result = store.buy(a, offer, running)
        if (result == PurchaseResult.DONE || result == PurchaseResult.PENDING) {
            val answered = refreshing.withLock { ask() }
            // Paid only counts once the store lists it.
            if (result == PurchaseResult.DONE && answered && !has(offer)) return PurchaseResult.PENDING
        }
        return result
    }

    /** Of a holiday pass. */
    private val Owned.end get() = boughtMillis + PASS_DAYS * DAY_MS

    private suspend fun has(offer: ProOffer) = memory.data.first().let {
        if (offer == ProOffer.HOLIDAY_PASS) (it[passUntil] ?: 0) > clock() else it[subscribed] == true
    }

    /** Asks the store, confirms new purchases and remembers the answer. False = no answer. */
    private suspend fun ask(): Boolean {
        val owned = store.owned() ?: return false
        val now = clock()
        var until = 0L
        for (o in owned.filter { it.paid }) {
            if (!o.confirmed) store.confirm(o.token)
            if (o.product == Product.HOLIDAY_PASS && o.end > now) until = maxOf(until, o.end)
        }
        remember {
            it[subscribed] = owned.any { o -> o.product == Product.PRO && o.paid }
            it[answered] = now
            it[passUntil] = until
        }
        show()
        return true
    }

    private suspend fun show() {
        val now = clock()
        remember {
            if (it[firstStart] == null) it[firstStart] = now
            it[latestSeen] = maxOf(it[latestSeen] ?: 0, now)
        }
        val p = try { memory.data.first() } catch (_: IOException) {
            // Nothing is unlocked by a broken memory; a purchase shows again as soon as it can be read.
            if (statusFlow.value.kind == ProKind.UNKNOWN) statusFlow.value = ProStatus(ProKind.FREE)
            return
        }
        statusFlow.value = ProRules.status(
            p[firstStart] ?: now, p[latestSeen] ?: now, now, p[subscribed] == true, p[passUntil]?.takeIf { it > 0 }, p[answered] ?: 0,
        )
    }

    /** If the storage is full, the last answer stays and the store is asked again at the next start. */
    private suspend fun remember(change: (MutablePreferences) -> Unit) {
        try { memory.edit { change(it) } } catch (_: IOException) { }
    }

    companion object {
        const val PASS_DAYS = 30L
        private const val DAY_MS = 24 * 3600_000L
        private val firstStart = longPreferencesKey("firstStart")
        private val latestSeen = longPreferencesKey("latestSeen")
        private val subscribed = booleanPreferencesKey("subscribed")
        private val answered = longPreferencesKey("answered")
        private val passUntil = longPreferencesKey("passUntil")
    }
}
