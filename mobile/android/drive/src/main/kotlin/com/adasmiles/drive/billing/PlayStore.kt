package com.adasmiles.drive.billing

import android.app.Activity
import android.content.Context
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProPrice
import com.adasmiles.contracts.PurchaseResult
import com.android.billingclient.api.AcknowledgePurchaseParams
import com.android.billingclient.api.BillingClient
import com.android.billingclient.api.BillingClient.BillingResponseCode
import com.android.billingclient.api.BillingClient.ProductType
import com.android.billingclient.api.BillingClientStateListener
import com.android.billingclient.api.BillingFlowParams
import com.android.billingclient.api.BillingFlowParams.ProductDetailsParams.SubscriptionProductReplacementParams
import com.android.billingclient.api.BillingResult
import com.android.billingclient.api.ConsumeParams
import com.android.billingclient.api.PendingPurchasesParams
import com.android.billingclient.api.ProductDetails
import com.android.billingclient.api.Purchase
import com.android.billingclient.api.QueryProductDetailsParams
import com.android.billingclient.api.QueryPurchasesParams
import com.android.billingclient.api.acknowledgePurchase
import com.android.billingclient.api.consumePurchase
import com.android.billingclient.api.queryProductDetails
import com.android.billingclient.api.queryPurchasesAsync
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull

/** Google Play. Products: subscription "pro" with base plans "monthly" and "yearly", one-time "holiday_pass". */
internal class PlayStore(context: Context) : Store {
    override var onChanged: () -> Unit = {}
    private val connecting = Mutex()
    @Volatile private var waiting: CompletableDeferred<PurchaseResult>? = null
    @Volatile private var details: Map<Product, ProductDetails> = emptyMap()

    private val client = BillingClient.newBuilder(context)
        .setListener { result, purchases ->
            // Without a waiting screen the purchase finished on its own, for example after a cash payment.
            waiting?.complete(result.toResult(purchases)) ?: onChanged()
        }
        .enablePendingPurchases(PendingPurchasesParams.newBuilder().enableOneTimeProducts().build())
        .enableAutoServiceReconnection()
        .build()

    /** False if the phone has no Play Store or nobody is signed in. */
    suspend fun connect(): Boolean = connecting.withLock {
        if (client.isReady) return true
        val done = CompletableDeferred<Boolean>()
        client.startConnection(object : BillingClientStateListener {
            override fun onBillingSetupFinished(result: BillingResult) { done.complete(result.responseCode == BillingResponseCode.OK) }
            override fun onBillingServiceDisconnected() { done.complete(false) }
        })
        withTimeoutOrNull(CONNECT_MS) { done.await() } ?: false
    }

    override suspend fun owned(): List<Owned>? {
        if (!connect()) return null
        val all = mutableListOf<Owned>()
        for (type in listOf(ProductType.SUBS, ProductType.INAPP)) {
            val r = client.queryPurchasesAsync(QueryPurchasesParams.newBuilder().setProductType(type).build())
            if (r.billingResult.responseCode != BillingResponseCode.OK) return null
            for (p in r.purchasesList) for (item in p.productsList) {
                val product = Product.entries.find { it.id == item.productId } ?: continue
                all += Owned(product, p.purchaseToken, p.purchaseTime, p.purchaseState == Purchase.PurchaseState.PURCHASED, p.isAcknowledged)
            }
        }
        return all
    }

    override suspend fun prices(): List<ProPrice> {
        if (!connect()) return emptyList()
        val found = mutableMapOf<Product, ProductDetails>()
        // One request per type: the store refuses mixed lists.
        for ((product, type) in listOf(Product.PRO to ProductType.SUBS, Product.HOLIDAY_PASS to ProductType.INAPP)) {
            val query = QueryProductDetailsParams.newBuilder().setProductList(listOf(
                QueryProductDetailsParams.Product.newBuilder().setProductId(product.id).setProductType(type).build(),
            )).build()
            client.queryProductDetails(query).productDetailsList?.firstOrNull()?.let { found[product] = it }
        }
        details = found
        return ProOffer.entries.mapNotNull { offer ->
            val d = found[offer.product] ?: return@mapNotNull null
            val price = if (offer == ProOffer.HOLIDAY_PASS) d.oneTimePurchaseOfferDetails?.formattedPrice
            else d.plan(offer)?.pricingPhases?.pricingPhaseList?.lastOrNull()?.formattedPrice
            price?.let { ProPrice(offer, it) }
        }
    }

    override suspend fun buy(activity: Activity, offer: ProOffer, replaces: String?): PurchaseResult {
        if (details[offer.product] == null) prices()
        val d = details[offer.product] ?: return PurchaseResult.UNAVAILABLE
        val token = if (offer == ProOffer.HOLIDAY_PASS) d.oneTimePurchaseOfferDetails?.offerToken
        else d.plan(offer)?.offerToken ?: return PurchaseResult.UNAVAILABLE
        val item = BillingFlowParams.ProductDetailsParams.newBuilder().setProductDetails(d)
        if (token != null) item.setOfferToken(token)
        // The rest of the old period is credited.
        if (replaces != null) item.setSubscriptionProductReplacementParams(
            SubscriptionProductReplacementParams.newBuilder().setOldProductId(offer.product.id)
                .setReplacementMode(SubscriptionProductReplacementParams.ReplacementMode.WITH_TIME_PRORATION).build(),
        )
        val params = BillingFlowParams.newBuilder().setProductDetailsParamsList(listOf(item.build()))
        if (replaces != null) params.setSubscriptionUpdateParams(
            BillingFlowParams.SubscriptionUpdateParams.newBuilder().setOldPurchaseToken(replaces).build(),
        )
        val answer = CompletableDeferred<PurchaseResult>()
        waiting = answer
        try {
            val started = withContext(Dispatchers.Main) { client.launchBillingFlow(activity, params.build()) }
            return if (started.responseCode == BillingResponseCode.OK) answer.await() else started.toResult(null)
        } finally { waiting = null }
    }

    override suspend fun confirm(token: String) = connect() &&
        client.acknowledgePurchase(AcknowledgePurchaseParams.newBuilder().setPurchaseToken(token).build()).responseCode == BillingResponseCode.OK

    override suspend fun useUp(token: String) = connect() &&
        client.consumePurchase(ConsumeParams.newBuilder().setPurchaseToken(token).build()).billingResult.responseCode == BillingResponseCode.OK

    private companion object {
        const val CONNECT_MS = 10_000L

        val ProOffer.product get() = if (this == ProOffer.HOLIDAY_PASS) Product.HOLIDAY_PASS else Product.PRO

        /** The plain base plan, not a special offer that this buyer may not be entitled to. */
        fun ProductDetails.plan(offer: ProOffer) = subscriptionOfferDetails
            ?.filter { it.basePlanId == if (offer == ProOffer.YEARLY) "yearly" else "monthly" }
            ?.let { plans -> plans.firstOrNull { it.offerId == null } ?: plans.firstOrNull() }

        fun BillingResult.toResult(purchases: List<Purchase>?) = when (responseCode) {
            BillingResponseCode.OK, BillingResponseCode.ITEM_ALREADY_OWNED ->
                if (purchases?.any { it.purchaseState == Purchase.PurchaseState.PENDING } == true) PurchaseResult.PENDING else PurchaseResult.DONE
            BillingResponseCode.USER_CANCELED -> PurchaseResult.CANCELLED
            BillingResponseCode.BILLING_UNAVAILABLE, BillingResponseCode.SERVICE_UNAVAILABLE, BillingResponseCode.SERVICE_DISCONNECTED,
            BillingResponseCode.NETWORK_ERROR, BillingResponseCode.ITEM_UNAVAILABLE, BillingResponseCode.FEATURE_NOT_SUPPORTED -> PurchaseResult.UNAVAILABLE
            else -> PurchaseResult.FAILED
        }
    }
}
