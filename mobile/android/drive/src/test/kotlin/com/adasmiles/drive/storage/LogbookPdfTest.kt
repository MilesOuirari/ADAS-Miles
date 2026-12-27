package com.adasmiles.drive.storage

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.trip.Logbook
import com.adasmiles.trip.LogbookEntry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.ZoneId

@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class LogbookPdfTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val car = CarProfile(id = 1, name = "VW Golf 1.5 TSI", plate = "M-AB 1234", odometerKm = 41_000.0)
    private val zone = ZoneId.of("Europe/Berlin")
    private val entries = mutableListOf<LogbookEntry>()
    private var odometer = 41_000.0

    private fun trip(id: Long, day: Int, km: Double, purpose: TripPurpose, business: BusinessDetails = BusinessDetails(), note: String = "") {
        val start = LocalDateTime.of(2026, 3, 1, 7, 45).plusDays(day.toLong()).atZone(zone).toInstant().toEpochMilli()
        val end = start + (km * 60_000).toLong()
        val t = TripRecord(
            id = id, carId = 1, startMillis = start, endMillis = end, zoneId = zone.id, totals = TripTotals(distanceM = km * 1000),
            startPlace = "Hauptstraße 5, 80331 München", endPlace = "Dorfplatz 12, 86150 Augsburg", odometerStartKm = odometer, odometerEndKm = odometer + km,
            purpose = TripPurpose.OPEN,
        )
        odometer += km
        entries += Logbook.append(entries.lastOrNull(), t, car, end + 60_000)
        if (purpose != TripPurpose.OPEN) entries += Logbook.append(entries.last(), t.copy(purpose = purpose, business = business, note = note), car, end + 3600_000)
    }

    private fun year(trips: Int = 40) {
        for (i in 1..trips) when (i % 5) {
            1 -> trip(i.toLong(), i, 68.4, TripPurpose.BUSINESS, BusinessDetails("Augsburg, Werk 2", "Beratung zur neuen Halle", "Beispiel GmbH, Frau Muster", "Baustelle auf der A 8, über Dachau"))
            2 -> trip(i.toLong(), i, 12.0, TripPurpose.PRIVATE)
            3 -> trip(i.toLong(), i, 17.3, TripPurpose.COMMUTE)
            4 -> trip(i.toLong(), i, 5.5, TripPurpose.OPEN)
            else -> { odometer += 23; trip(i.toLong(), i, 101.9, TripPurpose.BUSINESS, BusinessDetails(reason = "Besichtigung"), "Zusätzliche Notiz mit einem etwas längeren Text, der sicher nicht in eine Zeile passt") }
        }
    }

    private fun sheet(damaged: Long? = Logbook.firstDamaged(entries)) =
        LogbookText(context).sheet(entries, car, LocalDate.of(2026, 3, 1), LocalDate.of(2026, 12, 31), damaged, entries.lastOrNull()?.writtenMillis ?: 0)

    private fun draw(sheet: LogbookSheet): List<Bitmap> = LogbookPdf().pages(sheet).map(::draw)

    private fun draw(page: (Canvas) -> Unit): Bitmap =
        Bitmap.createBitmap(LogbookPdf.WIDTH * 2, LogbookPdf.HEIGHT * 2, Bitmap.Config.ARGB_8888).also {
            val c = Canvas(it)
            c.drawColor(Color.WHITE)
            c.scale(2f, 2f)
            page(c)
        }

    /** Rows of pixels with something other than paper. */
    private fun ink(b: Bitmap, left: Int = 0, right: Int = b.width): List<Int> {
        val line = IntArray(right - left)
        return (0 until b.height).filter { y -> b.getPixels(line, 0, line.size, left, y, line.size, 1); line.any { it != Color.WHITE } }
    }

    /** To look at the pages: run the tests with the system property miles.pictures = folder. */
    private fun keep(name: String, pages: List<Bitmap>) {
        val folder = System.getProperty("miles.pictures") ?: return
        pages.forEachIndexed { i, b -> File(folder, "$name-${i + 1}.png").outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) } }
    }

    @Config(qualifiers = "de")
    @Test fun `a German logbook over several pages`() {
        year()
        val s = sheet()
        val pages = draw(s).also { keep("de", it) }
        assertTrue("${pages.size} pages", pages.size in 3..12)
        val margin = 36 * 2
        for (b in pages) {
            val rows = ink(b)
            assertTrue("starts below the margin", rows.first() >= margin)
            assertTrue("no page is empty", rows.first() < b.height - margin)
            assertTrue("nothing runs off the page", rows.last() < b.height - 18)
            assertTrue("nothing beside the margins", ink(b, 0, margin - 2).isEmpty() && ink(b, b.width - margin + 2, b.width).isEmpty())
            assertTrue("table and footer do not touch", (b.height - margin + 1 until b.height - margin + 8).none { it in rows })
        }
        assertEquals(40, s.rows.size)
        assertEquals("Fahrtenbuch", s.title)
        assertTrue(s.intact)
    }

    @Test fun `no logbook ends with an empty page`() {
        for (trips in 20..45) {
            entries.clear()
            year(trips)
            val last = draw(LogbookPdf().pages(sheet()).last())
            assertTrue("$trips trips", ink(last).first() < last.height - 36 * 2)
            last.recycle()
        }
    }

    @Test fun `an English logbook`() {
        year(8)
        keep("en", draw(sheet()))
        val s = sheet()
        assertEquals(listOf("1", "02 Mar 2026\n07:45 – 08:53", "Hauptstraße 5, 80331 München\nAugsburg, Werk 2", "41,000.0\n41,068.4", "68.4", "Business\n(changed)",
            "Beratung zur neuen Halle\nBeispiel GmbH, Frau Muster\nBaustelle auf der A 8, über Dachau"), s.rows[0])
        assertEquals("private trips show no places", "–", s.rows[1][2])
        assertEquals(listOf("Total", "8", "302.8", "100%"), s.sums.last())
        assertEquals("shares add up", 302.8, s.sums.dropLast(1).sumOf { it[2].toDouble() }, 0.05)
        assertTrue(s.rows[4][6], "23.0\u00A0km before this trip are missing" in s.rows[4][6])
        assertEquals("one trip was never changed", 7, s.history.size)
        assertTrue("${s.history[0]}", "Type: Open → Business" in s.history[0].second[1])
    }

    @Test fun `a changed entry is named, an empty period says so`() {
        year(3)
        entries[1] = entries[1].copy(content = entries[1].content.replace("68.4", "168.4"))
        val s = sheet()
        assertFalse(s.intact)
        assertTrue(s.check, "2" in s.check)
        assertTrue("DAMAGED" in s.rows[0][6])
        entries.clear()
        assertEquals(1, draw(sheet()).size)
        assertTrue(sheet().rows.isEmpty())
    }

    @Test fun `very long words do not break the table`() {
        trip(1, 1, 5.0, TripPurpose.BUSINESS, BusinessDetails("x".repeat(400), "y ".repeat(6000), "", ""))
        val pages = draw(sheet())
        assertTrue(pages.all { ink(it).last() < it.height - 18 })
    }
}
