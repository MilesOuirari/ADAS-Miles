package com.adasmiles.drive.billing

import android.app.Activity
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.emptyPreferences
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProOffer
import com.adasmiles.contracts.ProPrice
import com.adasmiles.contracts.PurchaseResult
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import java.io.IOException

@RunWith(AndroidJUnit4::class)
class ProStoreTest {
    private val day = 24 * 3600_000L
    private var now = 1_780_000_000_000L

    private inner class FakeStore : Store {
        override var onChanged: () -> Unit = {}
        var online = true
        val owned = mutableListOf<Owned>()
        val confirmed = mutableListOf<String>()
        val usedUp = mutableListOf<String>()
        var result = PurchaseResult.DONE
        var delivers = true
        var replaced: String? = null
        override suspend fun owned() = if (online) owned.toList() else null
        override suspend fun prices() = if (online) listOf(ProPrice(ProOffer.YEARLY, "39,99 €")) else emptyList()
        override suspend fun buy(activity: Activity, offer: ProOffer, replaces: String?): PurchaseResult {
            replaced = replaces
            if (delivers && result != PurchaseResult.CANCELLED) {
                val p = if (offer == ProOffer.HOLIDAY_PASS) Product.HOLIDAY_PASS else Product.PRO
                owned.removeAll { it.product == p }
                owned += Owned(p, "t${offer.name}", now, result == PurchaseResult.DONE, confirmed = false)
            }
            return result
        }
        override suspend fun confirm(token: String): Boolean {
            confirmed += token
            owned.replaceAll { if (it.token == token) it.copy(confirmed = true) else it }
            return true
        }
        override suspend fun useUp(token: String): Boolean { usedUp += token; owned.removeAll { it.token == token }; return true }
    }

    /** Survives a restart of [ProStore] like a file. */
    private class Memory : DataStore<Preferences> {
        val state = MutableStateFlow(emptyPreferences())
        var broken = false
        override val data: Flow<Preferences> = flow { if (broken) throw IOException("disk"); emit(state.value) }
        override suspend fun updateData(transform: suspend (t: Preferences) -> Preferences): Preferences {
            if (broken) throw IOException("disk")
            return transform(state.value).also { state.value = it }
        }
    }

    private val memory = Memory()
    private val shop = FakeStore()
    private val activity = Robolectric.buildActivity(Activity::class.java).get()
    private fun start() = ProStore(memory, shop, CoroutineScope(Dispatchers.Unconfined)) { now }.also { runBlocking { it.refresh() } }
    private fun ProStore.kind() = status.value.kind

    @Test fun `trial, then free with the basic functions`() {
        assertEquals(ProKind.TRIAL to 14, start().status.value.let { it.kind to it.daysLeft })
        now += 13 * day
        assertEquals(ProKind.TRIAL to 1, start().status.value.let { it.kind to it.daysLeft })
        now += day
        val p = start()
        assertEquals(ProKind.FREE, p.kind())
        assertTrue(ProFeature.entries.none { p.status.value.has(it) })
        now -= 10 * day
        assertEquals("setting the clock back does not help", ProKind.FREE, start().kind())
    }

    @Test fun `a subscription is confirmed and unlocks`() = runBlocking {
        val p = start()
        now += 20 * day
        assertEquals(PurchaseResult.DONE, p.buy(activity, ProOffer.YEARLY))
        assertEquals(ProKind.SUBSCRIBED, p.kind())
        assertEquals(listOf("tYEARLY"), shop.confirmed)
        p.refresh()
        assertEquals("confirmed once", 1, shop.confirmed.size)
        assertEquals("39,99 €", p.prices.value.single().price)
    }

    @Test fun `changing the period replaces the running subscription`() = runBlocking {
        val p = start()
        p.buy(activity, ProOffer.MONTHLY)
        assertEquals(null, shop.replaced)
        p.buy(activity, ProOffer.YEARLY)
        assertEquals("tMONTHLY", shop.replaced)
        p.buy(activity, ProOffer.HOLIDAY_PASS)
        assertEquals(null, shop.replaced)
    }

    @Test fun `open payment unlocks nothing until it arrives`() = runBlocking {
        val p = start()
        now += 20 * day
        shop.result = PurchaseResult.PENDING
        assertEquals(PurchaseResult.PENDING, p.buy(activity, ProOffer.YEARLY))
        assertEquals(ProKind.FREE, start().kind())
        assertTrue("must not be confirmed before it is paid", shop.confirmed.isEmpty())
        shop.owned.replaceAll { it.copy(paid = true) }
        shop.onChanged()
        val later = start()
        assertEquals(ProKind.SUBSCRIBED, later.kind())
        assertEquals(1, shop.confirmed.size)
    }

    @Test fun `a purchase the store does not list is not believed`() = runBlocking {
        val p = start()
        now += 20 * day
        shop.delivers = false
        assertEquals(PurchaseResult.PENDING, p.buy(activity, ProOffer.YEARLY))
        assertEquals(ProKind.FREE, start().kind())
    }

    @Test fun `cancelled, refused and offline change nothing`() = runBlocking {
        val p = start()
        now += 20 * day
        p.refresh()
        shop.result = PurchaseResult.CANCELLED
        assertEquals(PurchaseResult.CANCELLED, p.buy(activity, ProOffer.YEARLY))
        shop.online = false
        assertEquals(PurchaseResult.UNAVAILABLE, p.buy(activity, ProOffer.YEARLY))
        assertEquals(PurchaseResult.FAILED, p.buy("no activity", ProOffer.YEARLY))
        assertEquals(ProKind.FREE, p.kind())
        assertFalse(p.restore())
    }

    @Test fun `offline Pro goes on for two weeks, then ends, then comes back`() = runBlocking {
        start().buy(activity, ProOffer.YEARLY)
        shop.online = false
        now += 13 * day
        assertEquals(ProKind.SUBSCRIBED, start().kind())
        now += 2 * day
        assertEquals(ProKind.FREE, start().kind())
        shop.online = true
        val p = start()
        assertEquals(ProKind.SUBSCRIBED, p.kind())
        assertTrue(p.restore())
    }

    @Test fun `an ended subscription is gone with the next answer`() = runBlocking {
        val p = start()
        now += 20 * day
        p.buy(activity, ProOffer.MONTHLY)
        shop.owned.clear()
        p.refresh()
        assertEquals(ProKind.FREE, p.kind())
        assertFalse(p.restore())
    }

    @Test fun `the holiday pass runs thirty days, also offline, and can be bought again`() = runBlocking {
        val p = start()
        now += 20 * day
        assertEquals(PurchaseResult.DONE, p.buy(activity, ProOffer.HOLIDAY_PASS))
        assertEquals(ProKind.PASS to 30, p.status.value.let { it.kind to it.daysLeft })
        shop.online = false
        now += 29 * day
        assertEquals(ProKind.PASS to 1, start().status.value.let { it.kind to it.daysLeft })
        now += 2 * day
        assertEquals(ProKind.FREE, start().kind())
        shop.online = true
        val after = start()
        assertEquals(PurchaseResult.DONE, after.buy(activity, ProOffer.HOLIDAY_PASS))
        assertEquals("the store gives it free for sale", listOf("tHOLIDAY_PASS"), shop.usedUp)
        assertEquals(ProKind.PASS, after.kind())
    }

    @Test fun `a clock that was wrong for a while costs no paid pass`() = runBlocking {
        val p = start()
        now += 20 * day
        p.buy(activity, ProOffer.HOLIDAY_PASS)
        now += 40 * day
        assertEquals(ProKind.FREE, start().kind())
        now -= 39 * day
        assertEquals(ProKind.PASS to 29, start().status.value.let { it.kind to it.daysLeft })
    }

    @Test fun `a broken memory unlocks nothing`() {
        memory.broken = true
        assertEquals(ProKind.FREE, start().kind())
    }
}
