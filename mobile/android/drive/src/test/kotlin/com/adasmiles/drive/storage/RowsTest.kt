package com.adasmiles.drive.storage

import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.TipKind
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.contracts.ViewMode
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Test
import java.lang.reflect.Constructor

/** An object whose every field differs from its default, so a forgotten or swapped field is noticed. */
internal inline fun <reified T : Any> filled(vararg fixed: Pair<Class<*>, Any>, switches: (Int) -> Boolean = { true }): T {
    val special = fixed.toMap()
    val c = T::class.java.declaredConstructors.filter { it.parameters.none { p -> p.type.simpleName == "DefaultConstructorMarker" } }.maxBy { it.parameterCount } as Constructor<*>
    val values = c.parameterTypes.mapIndexed { i, t ->
        special[t] ?: when (t) {
            Int::class.java -> i + 2
            Long::class.java -> i + 1000L
            Float::class.java -> 0.71f + i * 0.001f
            Double::class.java, Double::class.javaObjectType -> i + 0.25
            Boolean::class.java -> switches(i)
            String::class.java -> "text $i ü"
            else -> error("no value for $t")
        }
    }
    return c.newInstance(*values.toTypedArray()) as T
}

/** Names of fields that look the same in both objects. */
internal fun same(a: Any, b: Any): List<String> = a.javaClass.declaredFields.filter { it.name != "Companion" && !it.name.startsWith("$") }
    .filter { it.isAccessible = true; it.get(a) == it.get(b) }.map { it.name }

class RowsTest {
    private val totals = filled<TripTotals>(Map::class.java to emptyMap<Any, Any>())
        .copy(alerts = mapOf(AlertKind.TOO_CLOSE to 3, AlertKind.SPEEDING to 1), avoidable = mapOf(TipKind.KEEP_DISTANCE to 0.4))

    @Test fun `totals survive in full`() {
        assertEquals("every field is filled in this test", emptyList<String>(), same(totals, TripTotals()))
        assertEquals(totals, Totals.read(Totals.write(totals)))
        assertEquals(TripTotals(), Totals.read(Totals.write(TripTotals())))
    }

    @Test fun `totals of other versions of the app can be read`() {
        assertEquals("older", TripTotals(distanceM = 1200.0), Totals.read("""{"distanceM":1200.0}"""))
        val newer = """{"distanceM":5,"alerts":{"TOO_CLOSE":2,"NEW_KIND":9},"somethingNew":{"a":[1]},"hardBrakes":"x"}"""
        assertEquals(TripTotals(distanceM = 5.0, alerts = mapOf(AlertKind.TOO_CLOSE to 2)), Totals.read(newer))
        for (broken in listOf("", "{", "[]", "null", "7")) assertEquals(TripTotals(), Totals.read(broken))
    }

    @Test fun `cars, fill-ups and trips survive in full`() {
        val car = filled<CarProfile>(Energy::class.java to Energy.LPG)
        assertEquals(emptyList<String>(), same(car, CarProfile()))
        assertEquals(car, car.toRow(5).toProfile())
        val fill = filled<FillUp>()
        assertEquals(fill, fill.toRow().toFillUp())
        val trip = filled<TripRecord>(TripTotals::class.java to totals, TripPurpose::class.java to TripPurpose.COMMUTE, BusinessDetails::class.java to filled<BusinessDetails>())
        assertEquals(trip, trip.toRow().toRecord())
    }

    @Test fun `an unknown kind falls back`() {
        assertEquals(Energy.PETROL, CarProfile().toRow(0).copy(energy = "HYDROGEN").toProfile().energy)
    }

    @Test fun `diagram points keep missing values`() {
        val points = listOf(TripPoint(0f, 0f, 0f, null, 0, null), TripPoint(1.5f, 20f, 13.9f, 6.4f, 50, 512f), TripPoint(2f, 30f, 14f, null, -1, 511f))
        assertEquals(points, Points.read(Points.write(points)))
        assertEquals(emptyList<TripPoint>(), Points.read(Points.write(emptyList())))
        val data = Points.write(points)
        assertEquals("cut off", emptyList<TripPoint>(), Points.read(data.copyOf(data.size - 1)))
        assertEquals("other version", emptyList<TripPoint>(), Points.read(data.clone().also { it[3] = 9 }))
        assertEquals(emptyList<TripPoint>(), Points.read(null))
        assertNotEquals(0, data.size)
    }

    @Test fun `helper notices fields that were not filled`() {
        assertEquals(listOf("onboardingDone"), same(filled<Settings>(Look::class.java to Look.NIGHT, ViewMode::class.java to ViewMode.TOP).copy(onboardingDone = false), Settings()).filter { it == "onboardingDone" })
    }
}
