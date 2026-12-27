package com.adasmiles.drive.billing

import android.app.Activity
import android.app.AlertDialog
import android.content.Context
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProPrice
import com.adasmiles.contracts.PurchaseResult
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Debug builds: the real store if it answers, otherwise a shop without money. Not part of released apps. */
internal fun createStore(context: Context): Store = DebugStore(PlayStore(context), PretendStore())

private class DebugStore(private val real: PlayStore, private val pretend: PretendStore) : Store {
    override var onChanged: () -> Unit = {}
        set(value) { field = value; real.onChanged = value }

    private suspend fun best(): Store = if (real.connect() && real.prices().isNotEmpty()) real else pretend
    override suspend fun owned() = best().owned()
    override suspend fun prices() = best().prices()
    override suspend fun buy(activity: Activity, offer: ProOffer, replaces: String?) = best().buy(activity, offer, replaces)
    override suspend fun confirm(token: String) = best().confirm(token)
    override suspend fun useUp(token: String) = best().useUp(token)
}

/** Purchases last until the app is closed. */
private class PretendStore : Store {
    override var onChanged: () -> Unit = {}
    private val bought = mutableListOf<Owned>()

    override suspend fun owned(): List<Owned> = synchronized(bought) { bought.toList() }
    override suspend fun prices() = listOf(
        ProPrice(ProOffer.MONTHLY, "TEST 1,00 €"), ProPrice(ProOffer.YEARLY, "TEST 2,00 €"), ProPrice(ProOffer.HOLIDAY_PASS, "TEST 3,00 €"),
    )

    override suspend fun buy(activity: Activity, offer: ProOffer, replaces: String?): PurchaseResult {
        val answer = CompletableDeferred<PurchaseResult>()
        withContext(Dispatchers.Main) {
            AlertDialog.Builder(activity).setTitle("TEST PURCHASE").setMessage("$offer\nDebug build: no money is involved.")
                .setPositiveButton("Buy") { _, _ -> answer.complete(PurchaseResult.DONE) }
                .setNeutralButton("Pay later") { _, _ -> answer.complete(PurchaseResult.PENDING) }
                .setOnDismissListener { answer.complete(PurchaseResult.CANCELLED) }
                .show()
        }
        val result = answer.await()
        if (result == PurchaseResult.DONE || result == PurchaseResult.PENDING) synchronized(bought) {
            val product = if (offer == ProOffer.HOLIDAY_PASS) Product.HOLIDAY_PASS else Product.PRO
            bought.removeAll { it.product == product }
            bought += Owned(product, "test-$offer", System.currentTimeMillis(), result == PurchaseResult.DONE, confirmed = false)
        }
        return result
    }

    override suspend fun confirm(token: String): Boolean = synchronized(bought) {
        bought.replaceAll { if (it.token == token) it.copy(confirmed = true) else it }
        true
    }

    override suspend fun useUp(token: String): Boolean = synchronized(bought) { bought.removeAll { it.token == token } }
}
