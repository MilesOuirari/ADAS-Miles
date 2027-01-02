package com.adasmiles.ui

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Energy
import java.time.ZoneId
import java.time.ZonedDateTime
import java.util.Locale
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
@Config(sdk = [37])
class FormatTest {
    private val german = Format(Locale.GERMANY)
    private val british = Format(Locale.UK, miles = true, currency = "GBP")

    private fun assertText(expected: String, actual: Any) = assertEquals(expected, actual.toString().replace('\u00A0', ' ').replace('\u202F', ' '))

    @Test fun speedFollowsTheUnit() {
        assertText("120 km/h", german.speed(120 / 3.6))
        assertText("70 mph", british.speed(70 * 0.44704))
        assertEquals(0, german.speedNumber(-0.3))
    }

    @Test fun distancesKeepOneDecimalBelowHundred() {
        assertText("0,4 km", german.distance(412.0))
        assertText("99,9 km", german.distance(99_940.0))
        assertText("100 km", german.distance(99_960.0))
        assertText("1.234 km", german.distance(1_234_100.0))
        assertText("10.0 mi", british.distance(16_093.44))
    }

    /** No more digits than the camera can measure. */
    @Test fun gapIsRoundedToWhatIsMeasured() {
        assertText("7 m", german.gap(7.4))
        assertText("60 m", german.gap(58.0))
        assertText("40 m", british.gap(41.9))
    }

    /** Somebody looks for that place through the windscreen: no finer than it can be known, no coarser than it helps. */
    @Test fun shortDistancesHaveTheStepsOfTheEye() {
        assertText("0 m", german.shortDistance(1.9))
        assertText("0 m", german.shortDistance(-3.0))
        assertText("85 m", german.shortDistance(83.0))
        assertText("410 m", german.shortDistance(412.0))
        assertText("990 m", german.shortDistance(994.0))
        assertText("1,0 km", german.shortDistance(995.0))
        assertText("23,4 km", german.shortDistance(23_400.0))
        assertText("450 yd", british.shortDistance(412.0))
        assertText("14.5 mi", british.shortDistance(23_400.0))
    }

    @Test fun degreesAndFileSizes() {
        assertText("25°", german.degrees(25.4))
        assertText("0°", german.degrees(-0.3))
        assertText("0 MB", german.size(0))
        assertText("1 MB", german.size(20_000))
        assertText("338 MB", german.size(338_000_000))
        assertText("2,4 GB", german.size(2_350_000_000))
        assertText("1.0 GB", british.size(999_600_000))
    }

    @Test fun consumptionFollowsTheEngine() {
        assertText("6,8 l/100 km", german.use(6.84, Energy.PETROL))
        assertText("17,2 kWh/100 km", german.use(17.2, Energy.ELECTRIC))
        assertText("0,8 l/h", german.useStanding(0.81, Energy.DIESEL))
        assertText("1,2 kW", german.useStanding(1.2, Energy.ELECTRIC))
    }

    @Test fun moneyFollowsLanguageAndCurrency() {
        assertText("3,53 €", german.money(3.531))
        assertText("£3.53", british.money(3.531))
        assertText("1,749 €/l", german.pricePerUnit(1.749, Energy.PETROL))
        assertText("€0.420/kWh", Format(Locale.UK).pricePerUnit(0.42, Energy.ELECTRIC))
        assertText("3,53 €", Format(Locale.GERMANY, currency = "nonsense").money(3.531))
    }

    @Test fun percentFollowsTheLanguage() {
        assertText("8 %", german.percent(0.08))
        assertText("8%", british.percent(0.08))
    }

    @Test fun durationsAndPositions() {
        assertText("0 min", german.duration(20.0))
        assertText("38 min", german.duration(2280.0))
        assertText("1:05 h", german.duration(3900.0))
        assertText("19:08", german.position(1148.6))
    }

    /** A number never stands on another line than its unit. */
    @Test fun valuesDoNotBreak() {
        for (f in listOf(german, british)) {
            val all = listOf(
                f.speed(20.0), f.distance(29_600.0), f.gap(24.0), f.seconds(1.8), f.use(6.8, Energy.PETROL), f.useStanding(0.8, Energy.PETROL),
                f.money(3.53), f.pricePerUnit(1.749, Energy.PETROL), f.percent(0.08), f.duration(2280.0), f.duration(3900.0),
            )
            for (x in all) assertFalse("$x", ' ' in x.toString())
        }
    }

    @Test fun noMinusBeforeZero() = assertText("0,0", german.number(-0.02, 1))

    @Test fun numbersAreReadAsPeopleTypeThem() {
        for (f in listOf(german, british)) {
            assertEquals(1.749, f.parse("1,749")!!, 1e-9)
            assertEquals(1.749, f.parse(" 1.749 ")!!, 1e-9)
            for (bad in listOf("", "l", "12a", "1,2,", "-")) assertNull(bad, f.parse(bad))
        }
        assertEquals(1234.5, german.parse("1.234,5")!!, 1e-9)
    }

    /** "64.310" on the odometer are not 64 kilometres. */
    @Test fun wholeValuesMayBeGrouped() {
        for (typed in listOf("64310", "64.310", "64,310", "64 310", "64'310")) assertEquals(typed, 64_310.0, german.parseWhole(typed)!!, 1e-9)
        assertEquals(1_390.0, british.parseWhole("1,390")!!, 1e-9)
        assertEquals(1_234_567.0, german.parseWhole("1.234.567")!!, 1e-9)
        assertEquals(12.5, german.parseWhole("12,5")!!, 1e-9)
    }

    @Test fun whatWasWrittenCanBeReadAgain() {
        for (f in listOf(german, british)) for (x in listOf(0.42, 1.749, 96.0, 64_310.0)) assertEquals(x, f.parse(f.plain(x, 3))!!, 1e-9)
    }

    @Test fun digitsStayLatin() {
        val arabic = Format(Locale.forLanguageTag("ar-EG"))
        assertEquals("120", arabic.number(120.0))
        assertEquals(true, arabic.clock(ZonedDateTime.of(2026, 12, 10, 7, 38, 0, 0, ZoneId.of("Europe/Berlin"))).contains("7:38"))
    }

    @Test fun anUnknownZoneFallsBack() = assertEquals(ZoneId.systemDefault(), Format.zone("Nowhere/Town"))
}
