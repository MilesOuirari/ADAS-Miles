package com.adasmiles.ui

import androidx.lifecycle.SavedStateHandle
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.FillUp
import com.adasmiles.trip.CarCatalogue
import com.adasmiles.ui.cars.CarForm
import com.adasmiles.ui.cars.FillUpViewModel
import com.adasmiles.ui.sample.FakeApp
import com.adasmiles.ui.sample.Samples
import java.util.Locale
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.test.UnconfinedTestDispatcher
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.setMain
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

@OptIn(ExperimentalCoroutinesApi::class)
@RunWith(AndroidJUnit4::class)
@Config(sdk = [37])
class CarFormTest {
    private val german = Format(Locale.GERMANY)
    private fun form(car: CarProfile = Samples.golf, format: Format = german) = CarForm(SavedStateHandle()).apply { fill(car, format) }

    @Before fun main() = Dispatchers.setMain(UnconfinedTestDispatcher())
    @After fun noMain() = Dispatchers.resetMain()

    @Test fun whatIsNotChangedStaysTheSame() {
        for (car in listOf(Samples.golf, Samples.zoe)) {
            val p = form(car).profile()!!
            assertEquals(car.copy(massKg = p.massKg, dragAreaM2 = p.dragAreaM2, odometerKm = p.odometerKm), p)
            assertEquals(car.massKg, p.massKg, 0.5)
            assertEquals(car.dragAreaM2, p.dragAreaM2, 0.005)
        }
        assertEquals("miles are only shown", 64_310.0, form(format = Format(Locale.UK, miles = true)).profile()!!.odometerKm!!, 1.0)
    }

    @Test fun impossibleValuesAreRefused() {
        val f = form()
        for ((item, bad) in listOf(CarForm.Item.MASS to "100", CarForm.Item.WIDTH to "18", CarForm.Item.BUMPER to "", CarForm.Item.PRICE to "0", CarForm.Item.POWER to "viel")) {
            val before = f.item(item).value
            f.set(item, bad)
            assertTrue("$item $bad", f.error(item))
            assertNull(f.profile())
            f.set(item, before)
        }
        f.set(CarForm.Item.OFFICIAL, "")
        assertFalse("may stay empty", f.error(CarForm.Item.OFFICIAL))
        assertNull(f.profile()!!.officialPer100Km)
    }

    @Test fun anElectricCarHasNoLitres() {
        val f = form()
        f.set("energy", Energy.ELECTRIC.name)
        f.set(CarForm.Item.LITRES, "")
        assertEquals(0.0, f.profile()!!.displacementL, 0.0)
        f.set("energy", Energy.PETROL.name)
        assertNull(f.profile())
    }

    @Test fun theHolderHangsLeftOrRight() {
        val f = form()
        f.set(CarForm.Item.OFFSET, "8")
        f.set("right", true)
        assertEquals(0.08, f.profile()!!.lensOffsetM, 1e-9)
        f.set("right", false)
        assertEquals(-0.08, f.profile()!!.lensOffsetM, 1e-9)
    }

    /** Another model from the list is still the same car on the same plate with the same holder. */
    @Test fun choosingAModelKeepsWhatIsPersonal() {
        val f = form()
        val polo = CarCatalogue.search("polo").first()
        f.choose(polo, german = true, german)
        val p = f.profile()!!
        assertEquals(polo.massKg.toDouble(), p.massKg, 0.5)
        assertEquals(listOf<Any?>(1L, "K-AM 1420", 1.72, -0.08, 0), listOf<Any?>(p.id, p.plate, p.lensToBumperM, p.lensOffsetM, p.paint))
        assertEquals("another engine has to be learned again", 1.0, p.learnedFactor, 0.0)
    }

    // Fill-ups

    private fun fillUp(miles: Boolean = false): Pair<FakeApp, FillUpViewModel> {
        val app = FakeApp(settings = Samples.settings.copy(miles = miles))
        return app to FillUpViewModel(app.deps, SavedStateHandle(), 1)
    }

    @Test fun anOdometerThatRunsBackwardsIsRefused() {
        val (app, m) = fillUp()
        val last = Samples.fillUps.maxOf { it.odometerKm!! }
        m.set("amount", "41,3")
        assertTrue("the odometer may stay empty", m.valid.value)
        m.set("odometer", german.plain(last - 10))
        assertTrue(m.odometerTooLow(m.odometer.value))
        assertFalse(m.valid.value)
        m.set("odometer", german.number(last + 600))
        assertTrue(m.valid.value)
        var closed = false
        m.save { closed = true }
        val saved = app.cars.fills.value.maxBy(FillUp::id)
        assertTrue(closed)
        assertEquals(41.3, saved.amount, 1e-9)
        assertEquals(last + 600, saved.odometerKm!!, 1e-6)
        assertTrue(saved.full)
    }

    /** The tank and a can on the same spot: the odometer has not moved. */
    @Test fun fillingTwiceInTheSamePlaceIsAllowed() {
        val (_, m) = fillUp()
        m.set("amount", "10")
        m.set("odometer", german.number(Samples.fillUps.maxOf { it.odometerKm!! }))
        assertFalse(m.odometerTooLow(m.odometer.value))
        assertTrue(m.valid.value)
    }

    /** After the system has ended the app in the background, the page is there before the database has answered. */
    @Test fun priceAndUnitWaitForTheCar() {
        val app = FakeApp(cars = emptyList())
        val m = FillUpViewModel(app.deps, SavedStateHandle(), Samples.zoe.id)
        assertEquals("nothing is better than the price of another car", "", m.price.value)
        app.cars.cars.value = listOf(Samples.golf, Samples.zoe)
        assertEquals("%.2f".format(Samples.zoe.pricePerUnit), m.price.value)
        assertFalse("nobody has typed anything", m.changed)
        m.set("price", "")
        assertEquals("an emptied field stays empty", "", m.price.value)
        assertTrue(m.changed)
    }

    @Test fun milesAreStoredAsKilometres() {
        val (_, m) = fillUp(miles = true)
        assertEquals(64_373.76, m.odometerOf("40000")!!, 0.01)
    }

    @Test fun nonsenseIsNotSaved() {
        val (app, m) = fillUp()
        for (bad in listOf("", "0", "900", "voll")) { m.set("amount", bad); assertFalse(bad, m.valid.value) }
        m.save { }
        assertEquals(Samples.fillUps.size, app.cars.fills.value.size)
        assertNotNull(m.priceOf(m.price.value))
    }
}
