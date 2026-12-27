package com.adasmiles.drive.billing

import android.app.Activity
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProPrice
import com.adasmiles.contracts.PurchaseResult

internal enum class Product(val id: String) { PRO("pro"), HOLIDAY_PASS("holiday_pass") }

/** One purchase as the store reports it. */
internal data class Owned(
    val product: Product, val token: String, val boughtMillis: Long,
    /** False while the payment is still open, for example cash at a shop. */
    val paid: Boolean,
    /** The store refunds purchases that the app does not confirm within three days. */
    val confirmed: Boolean,
)

/** The shop behind [ProStore]. All calls are safe from any thread. */
internal interface Store {
    /** Purchases that finished while no screen was waiting for them, such as an open payment. */
    var onChanged: () -> Unit

    /** Everything that is bought and still valid; null = the store cannot be reached. */
    suspend fun owned(): List<Owned>?
    suspend fun prices(): List<ProPrice>
    /** `replaces`: token of the running subscription when its period is changed. */
    suspend fun buy(activity: Activity, offer: ProOffer, replaces: String?): PurchaseResult
    suspend fun confirm(token: String): Boolean
    /** Makes a used up holiday pass available again. */
    suspend fun useUp(token: String): Boolean
}
