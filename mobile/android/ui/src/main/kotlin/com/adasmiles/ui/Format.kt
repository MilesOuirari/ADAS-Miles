package com.adasmiles.ui

import android.text.format.DateFormat
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.ReadOnlyComposable
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.isElectric
import java.text.NumberFormat
import java.text.ParsePosition
import java.time.DateTimeException
import java.time.Instant
import java.time.LocalDate
import java.time.YearMonth
import java.time.ZoneId
import java.time.ZonedDateTime
import java.time.format.DateTimeFormatter
import java.util.Currency
import java.util.Locale
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.roundToLong

/** A number and its unit, so that the screens can set them in different sizes. */
@Immutable
data class Measure(val number: String, val unit: String) {
    /** Never broken into two lines. */
    override fun toString() = if (unit.isEmpty()) number else "$number\u00A0$unit"
}

/** Turns SI values into text for the language of the phone and the units the driver has chosen. */
@Immutable
class Format(locale: Locale, val miles: Boolean = false, currency: String = "EUR", private val hours24: Boolean = true) {
    /** One set of digits everywhere: road signs and the speed always use these. */
    val locale: Locale = runCatching { Locale.Builder().setLocale(locale).setUnicodeLocaleKeyword("nu", "latn").build() }.getOrDefault(locale)
    private val money = runCatching { Currency.getInstance(currency) }.getOrDefault(Currency.getInstance("EUR"))
    val currencySymbol: String get() = if (money.currencyCode == "EUR") "€" else money.getSymbol(locale)

    fun number(x: Double, digits: Int = 0): String = NumberFormat.getNumberInstance(locale).apply {
        minimumFractionDigits = digits
        maximumFractionDigits = digits
    }.format(if (abs(x) < 0.5 * Math.pow(10.0, -digits.toDouble())) 0.0 else x)

    // Driving

    val speedUnit get() = if (miles) "mph" else "km/h"
    fun speedNumber(metresPerSecond: Double): Int = (metresPerSecond * if (miles) 3600 / MILE else 3.6).roundToInt().coerceAtLeast(0)
    fun speed(metresPerSecond: Double) = Measure(number(speedNumber(metresPerSecond).toDouble()), speedUnit)

    val distanceUnit get() = if (miles) "mi" else "km"
    /** Length of a way that was driven. */
    fun distance(metres: Double): Measure {
        val x = metres / if (miles) MILE else 1000.0
        return Measure(number(x, if (x < 99.95) 1 else 0), distanceUnit)
    }
    fun distanceKm(km: Double) = distance(km * 1000)
    /** Value of the odometer, which cars show without decimals. */
    fun odometer(km: Double) = Measure(number(km / if (miles) MILE / 1000 else 1.0), distanceUnit)

    /** Distance to the vehicle ahead: steps that the measurement can keep. */
    fun gap(metres: Double) = Measure(number(if (metres < 20) metres.roundToInt().toDouble() else (metres / 5).roundToInt() * 5.0), "m")
    fun seconds(s: Double) = Measure(number(s, 1), "s")
    fun height(metres: Double) = Measure(number(metres), "m")
    /** A way that is still to go, or how far something lies aside: fine steps below a kilometre, because one looks for that place. */
    fun shortDistance(metres: Double): Measure {
        val near = metres.coerceAtLeast(0.0) / if (miles) YARD else 1.0
        if (near >= 995) return distance(metres)
        val step = if (near < 100) 5 else 10
        return Measure(number((near / step).roundToInt() * step.toDouble()), if (miles) "yd" else "m")
    }
    fun degrees(x: Double) = number(x) + "°"

    fun duration(seconds: Double): String {
        val minutes = (seconds / 60).roundToLong().coerceAtLeast(0)
        return if (minutes < 60) "$minutes\u00A0min" else "${number((minutes / 60).toDouble())}:${"%02d".format(Locale.ROOT, minutes % 60)}\u00A0h"
    }
    /** Position in a recording. */
    fun position(seconds: Double): String = seconds.toLong().coerceAtLeast(0).let { "%d:%02d".format(Locale.ROOT, it / 60, it % 60) }

    /** Room that files take, counted in thousands as Android does. */
    fun size(bytes: Long): Measure {
        val mega = bytes.coerceAtLeast(0) / 1e6
        return if (mega < 999.5) Measure(number(if (mega > 0) mega.coerceAtLeast(1.0) else 0.0), "MB") else Measure(number(mega / 1000, if (mega < 99_950) 1 else 0), "GB")
    }

    // Energy and money

    fun energyUnit(e: Energy) = if (e.isElectric) "kWh" else "l"
    fun useUnit(e: Energy) = if (e.isElectric) "kWh/100\u00A0km" else "l/100\u00A0km"
    fun use(per100Km: Double, e: Energy) = Measure(number(per100Km, 1), useUnit(e))
    fun useStanding(perHour: Double, e: Energy) = Measure(number(perHour, 1), if (e.isElectric) "kW" else "l/h")
    fun energy(amount: Double, e: Energy) = Measure(number(amount, 1), energyUnit(e))

    fun money(x: Double, digits: Int = money.defaultFractionDigits.coerceAtLeast(0)): String = NumberFormat.getCurrencyInstance(locale).apply {
        currency = money
        minimumFractionDigits = digits
        maximumFractionDigits = digits
    }.format(x)
    /** Fuel is priced in tenths of a cent. */
    fun pricePerUnit(x: Double, e: Energy) = "${money(x, 3).trim()}/${energyUnit(e)}"

    /** 0.08 becomes "8 %" or "8%". */
    fun percent(share: Double): String = NumberFormat.getPercentInstance(locale).format(share)

    // Time

    private fun pattern(skeleton: String) = DateTimeFormatter.ofPattern(DateFormat.getBestDateTimePattern(locale, skeleton), locale)
    private val clock = pattern(if (hours24) "Hm" else "hm")
    private val day = pattern("EEEdMMM")
    private val dayYear = pattern("EEEdMMMyyyy")
    private val date = pattern("ddMMyyyy")
    private val month = pattern("LLLLyyyy")

    fun clock(t: ZonedDateTime): String = clock.format(t)
    fun clock(millis: Long, zoneId: String? = null): String = clock(at(millis, zoneId))
    fun day(t: ZonedDateTime): String = day.format(t)
    fun dayYear(t: ZonedDateTime): String = dayYear.format(t)
    fun date(d: LocalDate): String = date.format(d)
    fun month(m: YearMonth): String = month.format(m)

    /** Reads a number the way people type it: both separators are accepted. Null if it is none. */
    fun parse(text: String): Double? {
        val t = text.trim().replace("\u00A0", "").replace(" ", "")
        if (t.isEmpty()) return null
        t.replace(',', '.').takeIf { it.count { c -> c == '.' } <= 1 }?.let { return it.toDoubleOrNull()?.takeIf(Double::isFinite) }
        val at = ParsePosition(0)
        val n = NumberFormat.getNumberInstance(locale).parse(t, at)
        return if (n != null && at.index == t.length) n.toDouble() else null
    }
    /** For values such as an odometer that have no decimals worth typing: "64.310" means the same as "64310" everywhere. */
    fun parseWhole(text: String): Double? = parse(text.replace(Regex("(?<=\\d)[.,' ’\u00A0\u202F](?=\\d{3}(\\D|$))"), ""))

    /** For filling a field: no grouping, only the decimals that matter. */
    fun plain(x: Double, maxDigits: Int = 2): String = NumberFormat.getNumberInstance(locale).apply {
        isGroupingUsed = false
        maximumFractionDigits = maxDigits
    }.format(x)

    companion object {
        const val MILE = 1609.344
        private const val YARD = 0.9144

        fun zone(id: String?): ZoneId = try { if (id.isNullOrEmpty()) ZoneId.systemDefault() else ZoneId.of(id) } catch (_: DateTimeException) { ZoneId.systemDefault() }
        /** Date pickers count in UTC. */
        fun utc(d: LocalDate): Long = d.toEpochDay() * 86_400_000
        fun at(millis: Long, zoneId: String? = null): ZonedDateTime = Instant.ofEpochMilli(millis).atZone(zone(zoneId))
    }
}

val LocalFormat = staticCompositionLocalOf { Format(Locale.US) }

val format: Format @Composable @ReadOnlyComposable get() = LocalFormat.current

@Composable
internal fun rememberFormat(settings: Settings): Format {
    val locale = LocalConfiguration.current.locales[0]
    val hours24 = DateFormat.is24HourFormat(LocalContext.current)
    return remember(locale, settings.miles, settings.currency, hours24) { Format(locale, settings.miles, settings.currency, hours24) }
}
