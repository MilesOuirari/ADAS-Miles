package com.adasmiles.trip

import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.Energy.*
import java.text.Normalizer
import java.util.Locale
import kotlin.math.min
import kotlin.math.round

/**
 * Common cars on German roads for the set-up screen. All values are APPROXIMATE: typical figures of one common
 * version, rounded, for estimating the consumption; other engines and equipment differ. The driver can change
 * every value, and fill-ups correct the rest.
 */
object CarCatalogue {

    data class Entry(
        /** Empty for a type class such as "small car". */
        val brand: String,
        val model: String,
        /** Model series, engine and years, for example "VII 1.4 TSI, 2012-2019". */
        val version: String,
        val energy: Energy,
        /** Ready to drive with driver. */
        val massKg: Int,
        val dragAreaM2: Double,
        val powerKw: Int,
        val displacementL: Double,
        /** Published combined value per 100 km. */
        val officialPer100Km: Double,
        /** Published by the old test (NEDC, until about 2018), whose values are lower than those of the present one. */
        val oldTest: Boolean,
        val widthM: Double,
        /** Name in the other language of the app; type classes only. */
        val germanModel: String = model,
    ) {
        val years get() = version.substringAfterLast(", ", "")
        fun title(german: Boolean) = listOf(brand, if (german) germanModel else model, version.substringBeforeLast(", ")).filter { it.isNotBlank() }.joinToString(" ")

        /** The official value on the level of the present test, which is what [CarProfile.officialPer100Km] expects. */
        fun profile(german: Boolean) = CarProfile(
            name = title(german), energy = energy, massKg = massKg.toDouble(), dragAreaM2 = dragAreaM2, powerKw = powerKw.toDouble(),
            displacementL = displacementL, officialPer100Km = round(officialPer100Km * (if (oldTest) presentLevel() else 1.0) * 10) / 10,
            pricePerUnit = usualPrice(energy), widthM = widthM,
        )

        /** Real use exceeded the values of the old test by more from year to year, that of the present test by a constant share. */
        private fun presentLevel(): Double {
            val from = years.take(4).toInt()
            val to = years.drop(5).toIntOrNull() ?: LAST_OLD_YEAR
            val year = (from + min(to, LAST_OLD_YEAR)) / 2
            return (1 + OLD_TEST_GAP[(year - FIRST_GAP_YEAR).coerceIn(OLD_TEST_GAP.indices)] / 100.0) / EnergyModel.REAL_WORLD_GAP
        }
    }

    /** Percent by which cars in Europe used more than the old test said, by year (ICCT, From laboratory to road, 2018). */
    private val OLD_TEST_GAP = intArrayOf(8, 10, 11, 12, 11, 14, 16, 18, 20, 23, 27, 28, 33, 36, 39, 40, 39)
    private const val FIRST_GAP_YEAR = 2001
    private const val LAST_OLD_YEAR = 2018

    /** A start value until the first fill-up. */
    fun usualPrice(energy: Energy) = when (energy) {
        PETROL, HYBRID -> 1.75
        DIESEL -> 1.65
        LPG -> 1.10
        ELECTRIC -> 0.40
    }

    val entries: List<Entry> = catalogue()

    /**
     * Entries that contain every word of [query], best match first. Accents, capitals and common short names do not
     * matter ("golf 7", "mercedes c klasse", "skoda diesel"); one wrong letter is forgiven if nothing else fits.
     */
    fun search(query: String, max: Int = 30): List<Entry> {
        val words = words(query).map { SHORT_NAMES[it] ?: it }.take(8)
        if (words.isEmpty()) return entries.take(max)
        fun ranked(match: (String, String) -> Int) = index.mapNotNull { (entry, keys) ->
            val scores = words.map { w -> keys.maxOf { k -> match(w, k) } }
            if (scores.any { it == 0 }) null else entry to scores.sum()
        }.sortedByDescending { it.second }.map { it.first }.take(max)

        fun beginning(w: String, k: String) = if (k == w) 4 else if (k.startsWith(w)) 3 else if (w.length > 2 && w in k) 1 else 0
        // In "mercedes c class" the c means a model, not every word that begins with it.
        return ranked { w, k -> if (w.length == 1 && k != w) 0 else beginning(w, k) }
            .ifEmpty { ranked(::beginning) }
            .ifEmpty { ranked { w, k -> if (k.startsWith(w)) 2 else if (w.length >= 4 && oneTypingError(w, k.take(w.length + 1))) 1 else 0 } }
    }

    private val SHORT_NAMES = mapOf("volkswagen" to "vw", "merc" to "mercedes", "benz" to "mercedes", "klasse" to "class", "er" to "series", "reihe" to "series")
    private val ROMAN = mapOf("i" to "1", "ii" to "2", "iii" to "3", "iv" to "4", "v" to "5", "vi" to "6", "vii" to "7", "viii" to "8")

    private val index: List<Pair<Entry, Set<String>>> by lazy { entries.map { e ->
        val series = words(e.version).flatMap { listOfNotNull(it, ROMAN[it]) }
        val kind = when (e.energy) {
            PETROL -> "petrol benzin benziner"
            DIESEL -> "diesel"
            HYBRID -> "hybrid petrol benzin"
            LPG -> "lpg autogas gas"
            ELECTRIC -> "electric elektro ev strom"
        }
        e to (words("${e.brand} ${e.model} ${e.germanModel} $kind") + series + words(e.model).map { it.replace(".", "") }).toSet()
    } }

    private fun words(text: String): List<String> =
        Normalizer.normalize(text.lowercase(Locale.ROOT), Normalizer.Form.NFD).replace(Regex("\\p{M}+"), "").replace("ß", "ss")
            .replace(Regex("\\b(\\d)er\\b"), "$1 series").split(Regex("[^\\p{L}\\p{N}.]+")).map { it.trim('.') }.filter { it.isNotEmpty() }

    /** One letter wrong, missing or too many, compared with the beginning of [key]. */
    private fun oneTypingError(word: String, key: String): Boolean {
        val same = word.commonPrefixWith(key).length
        val a = word.drop(same)
        val b = key.drop(same)
        return b.startsWith(a.drop(1)) || (b.isNotEmpty() && (b.drop(1).startsWith(a.drop(1)) || b.drop(1).startsWith(a))) ||
            (a.length > 1 && b.length > 1 && a[0] == b[1] && a[1] == b[0] && b.drop(2).startsWith(a.drop(2)))
    }
}
