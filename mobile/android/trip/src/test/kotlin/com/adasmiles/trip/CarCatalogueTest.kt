package com.adasmiles.trip

import com.adasmiles.contracts.Energy
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs

class CarCatalogueTest {
    private fun names(query: String) = CarCatalogue.search(query).map { it.title(true) }

    @Test fun `every entry is plausible`() {
        val cars = CarCatalogue.entries
        assertTrue("${cars.size}", cars.size >= 60)
        assertEquals("names are unique", cars.size, cars.map { it.title(true) }.toSet().size)
        for (c in cars) {
            val name = c.title(true)
            assertTrue(name, c.massKg in 750..3500 && c.dragAreaM2 in 0.48..2.5 && c.powerKw in 40..350 && c.widthM in 1.5..2.4)
            if (c.energy == Energy.ELECTRIC) assertTrue(name, c.displacementL == 0.0 && c.officialPer100Km in 12.0..25.0)
            else assertTrue(name, c.displacementL in 0.8..3.0 && c.powerKw / c.displacementL in 35.0..110.0 && c.officialPer100Km in 3.0..12.0)
            if (c.brand.isEmpty()) assertTrue(name, c.years.isEmpty()) else assertTrue("$name ${c.years}", c.years.matches(Regex("(19|20)\\d\\d-((20)\\d\\d)?")))
            if (c.oldTest) assertTrue("$name can only have the old value if it was sold by 2018", c.years.take(4).toInt() <= 2018)
        }
    }

    /** Weight, size and engine come from one source each, the official value from another: they must fit together. */
    @Test fun `model and official value agree for every car`() {
        val none = EnergyModel.Constants(official = false)
        val ratios = CarCatalogue.entries.associate { e ->
            val p = e.profile(true)
            e.title(true) to p.officialPer100Km!! * EnergyModel.REAL_WORLD_GAP / EnergyModel(p, none).typicalPer100Km()
        }
        for ((name, r) in ratios) assertTrue("$name $r", r in 0.8..1.25)
        assertEquals(1.0, FuelLearning.median(ratios.values.toList()), 0.03)
        for (old in listOf(true, false)) for (energy in listOf(Energy.PETROL, Energy.DIESEL)) {
            val group = CarCatalogue.entries.filter { it.oldTest == old && it.energy == energy }.map { ratios.getValue(it.title(true)) }
            assertEquals("$energy, old test: $old", 1.0, FuelLearning.median(group), 0.04)
        }
    }

    @Test fun `old values are brought to the level of the present test by year`() {
        fun level(query: String) = CarCatalogue.search(query).first().let { it.profile(true).officialPer100Km!! / it.officialPer100Km }
        assertEquals("2005: 11 % above the old test, 19 % above the new one", 1.11 / 1.19, level("golf v 1.9"), 0.012)
        assertEquals("2015: 39 %", 1.39 / 1.19, level("golf vii 1.4"), 0.012)
        assertEquals("new test", 1.0, level("golf viii tsi"), 0.0)
    }

    @Test fun `search as people type`() {
        assertEquals("VW Golf VII 1.4 TSI", names("golf 7 benzin").first())
        assertEquals("VW Golf VIII 2.0 TDI", names("vw golf 8 diesel").first())
        assertTrue(names("volkswagen golf").all { it.startsWith("VW Golf") })
        assertTrue(names("mercedes c klasse").isNotEmpty() && names("mercedes c klasse").all { "C-Class" in it })
        assertTrue(names("skoda").size >= 5 && names("skoda").all { it.startsWith("Škoda") })
        assertTrue(names("3er bmw").isNotEmpty() && names("3er bmw").all { "BMW 3 Series" in it })
        assertEquals("VW ID.3 Pro", names("id3").first())
        assertTrue(names("wohnmobil").single().startsWith("Wohnmobil"))
        assertTrue(CarCatalogue.search("elektro").all { it.energy == Energy.ELECTRIC })
        assertTrue(CarCatalogue.search("autogas").all { it.energy == Energy.LPG })
        assertEquals(names("GOLF"), names("  golf "))
        assertTrue("while typing", names("vw g").isNotEmpty() && names("vw g").all { "Golf" in it })
    }

    @Test fun `one typing error is forgiven`() {
        for ((wrong, right) in mapOf("gplf" to "Golf", "octvia" to "Octavia", "tigaun" to "Tiguan", "fiestta" to "Fiesta", "corrolla" to "Corolla"))
            assertTrue("$wrong: ${names(wrong)}", names(wrong).isNotEmpty() && names(wrong).all { right in it })
    }

    @Test fun `nothing found, nothing asked, strange input`() {
        assertTrue(names("trabant").isEmpty())
        assertEquals(30, CarCatalogue.search("").size)
        assertEquals(30, CarCatalogue.search(" ;-) ").size)
        assertEquals(3, CarCatalogue.search("vw", 3).size)
        assertTrue(CarCatalogue.search("x".repeat(100_000)).isEmpty())
        assertTrue(CarCatalogue.search("(golf[*").isNotEmpty())
    }

    @Test fun `names in both languages`() {
        val e = CarCatalogue.search("kleinwagen benzin").first()
        assertEquals("Kleinwagen, Benzin", e.profile(true).name)
        assertEquals("Small car, petrol", e.profile(false).name)
        assertTrue(CarCatalogue.entries.all { abs(it.profile(true).pricePerUnit) > 0.1 })
    }
}
