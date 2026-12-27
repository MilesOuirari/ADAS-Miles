package com.adasmiles.drive.accident

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import androidx.exifinterface.media.ExifInterface
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.OtherParty
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File
import java.time.LocalDateTime
import java.time.ZoneId

@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class AccidentPdfTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val time = LocalDateTime.of(2026, 12, 10, 17, 5).atZone(ZoneId.of("Europe/Berlin")).toInstant().toEpochMilli()
    private val empty = AccidentReport(1, time, "Europe/Berlin")
    private val full = AccidentReport(
        1, time, "Europe/Berlin", 47.72345, 10.31234, "Hauptstraße 5, 87435 Kempten (Allgäu)",
        "Eva Muster", "VW Golf 1.5 TSI", "KE-AM 1420", "Beispiel Versicherung AG",
        listOf(
            OtherParty("Max Beispiel", "Dorfplatz 12, 86150 Augsburg", "0151 23456789", "A-XY 987", "Ford Transit, weiß", "Muster Versicherung", "KH 123.456.789-0"),
            OtherParty("Autovermietung Beispiel GmbH", "", "0831 1234", "M-Z 44", "Opel Corsa", "", ""),
        ),
        "Anna Zeugin, Bachweg 3, Kempten, 0170 1112223\nBert Zeuge, steht im blauen Haus gegenüber", "PI Kempten, Frau Meier", "BY 2026-12-10-4711", false,
        "Ich fuhr auf der Hauptstraße geradeaus. Der Transporter kam von rechts aus der Ausfahrt.\nIch bremste, es reichte nicht.", "Stoßstange vorn rechts, Scheinwerfer gebrochen",
    )

    /** Remembers every word and counts the lines. */
    private class Reader(b: Bitmap) : Canvas(b) {
        val words = StringBuilder()
        var lines = 0
        override fun drawLine(startX: Float, startY: Float, stopX: Float, stopY: Float, paint: Paint) { lines++; super.drawLine(startX, startY, stopX, stopY, paint) }
        override fun drawText(text: CharArray, index: Int, count: Int, x: Float, y: Float, paint: Paint) { words.append(String(text, index, count)).append('\n'); super.drawText(text, index, count, x, y, paint) }
        override fun drawText(text: String, x: Float, y: Float, paint: Paint) { words.append(text).append('\n'); super.drawText(text, x, y, paint) }
        override fun drawText(text: CharSequence, start: Int, end: Int, x: Float, y: Float, paint: Paint) { words.append(text, start, end).append('\n'); super.drawText(text, start, end, x, y, paint) }
        override fun drawTextRun(text: CharArray, index: Int, count: Int, contextIndex: Int, contextCount: Int, x: Float, y: Float, rtl: Boolean, paint: Paint) { words.append(String(text, index, count)); super.drawTextRun(text, index, count, contextIndex, contextCount, x, y, rtl, paint) }
        override fun drawTextRun(text: CharSequence, start: Int, end: Int, contextStart: Int, contextEnd: Int, x: Float, y: Float, rtl: Boolean, paint: Paint) { words.append(text, start, end); super.drawTextRun(text, start, end, contextStart, contextEnd, x, y, rtl, paint) }
    }

    private class Drawn(val pages: List<Bitmap>, val words: List<String>, val lines: Int)

    private fun draw(r: AccidentReport, photos: List<File> = emptyList(), name: String? = null): Drawn {
        val words = mutableListOf<String>()
        var lines = 0
        val pages = AccidentPdf().pages(AccidentText(context).sheet(r, photos, time + 3600_000)).map { page ->
            Bitmap.createBitmap(AccidentPdf.WIDTH * 2, AccidentPdf.HEIGHT * 2, Bitmap.Config.ARGB_8888).also {
                val c = Reader(it)
                c.drawColor(Color.WHITE)
                c.scale(2f, 2f)
                page(c)
                words += c.words.toString()
                lines += c.lines
            }
        }
        val folder = System.getProperty("miles.pictures")
        if (folder != null && name != null) pages.forEachIndexed { i, b -> File(folder, "accident-$name-${i + 1}.png").outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) } }
        return Drawn(pages, words, lines)
    }

    /** Rows of pixels with something other than paper. */
    private fun ink(b: Bitmap, left: Int = 0, right: Int = b.width): List<Int> {
        val line = IntArray(right - left)
        return (0 until b.height).filter { y -> b.getPixels(line, 0, line.size, left, y, line.size, 1); line.any { it != Color.WHITE } }
    }

    private fun fits(d: Drawn) {
        val margin = 36 * 2
        for ((i, b) in d.pages.withIndex()) {
            val rows = ink(b)
            assertTrue("page ${i + 1} starts below the margin", rows.first() >= margin)
            assertTrue("page ${i + 1} has more than a footer", rows.first() < b.height - margin)
            assertTrue("nothing runs off page ${i + 1}", rows.last() < b.height - 18)
            assertTrue("nothing beside the margins of page ${i + 1}", ink(b, 0, margin - 2).isEmpty() && ink(b, b.width - margin + 2, b.width).isEmpty())
            assertTrue("content and footer of page ${i + 1} do not touch", (b.height - margin + 1 until b.height - margin + 8).none { it in rows })
        }
    }

    private fun photos(n: Int): List<File> = (1..n).map { i ->
        File(context.cacheDir, "p$i.jpg").also { if (i % 3 == 2) TestPhoto.write(it, 1200, 900, ExifInterface.ORIENTATION_ROTATE_90) else TestPhoto.write(it, 1200, 900) }
    }

    @Config(qualifiers = "de")
    @Test fun `a German report holds everything that was noted`() {
        val d = draw(full, photos(5), "de")
        fits(d)
        val all = d.words.joinToString("").replace("\n", "")
        val typed = full.other.flatMap { listOf(it.name, it.address, it.phone, it.plate, it.car, it.insurer, it.policyNumber) } + full.witnesses.lines() + full.whatHappened.lines() +
            listOf(full.place, full.ownDriver, full.ownCar, full.ownPlate, full.ownInsurer, full.ownDamage, full.policeStation, full.policeNumber)
        for (t in typed) assertTrue("missing: $t", t.replace(" ", "") in all.replace(" ", ""))
        for (t in listOf("Unfallbericht", "10.12.2026", "17:05", "N 47.72345°, E 10.31234°", "nein", "Foto 5", "Anderer Beteiligter 2")) assertTrue("missing: $t", t in all)
        assertTrue("the notice comes last", d.words.last().indexOf("kein Schuldanerkenntnis") > d.words.last().indexOf("Foto 5"))
        assertTrue("page numbers", "Seite ${d.pages.size} von ${d.pages.size}" in d.words.last())
        for (secret in listOf("km/h", "Geschwindigkeit", "Aufzeichnung")) assertFalse(secret, secret in all)
    }

    @Test fun `an empty English report is a form to fill in`() {
        val d = draw(empty, name = "en-empty")
        fits(d)
        assertEquals("one sheet of paper", 1, d.pages.size)
        for (t in listOf("Accident report", "10 Dec 2026", "17:05", "The other party", "Policy number", "no admission of guilt")) assertTrue(t, t in d.words[0])
        assertFalse("no heading without photos", "Photos" in d.words[0])
        assertEquals("a line for each of the 18 details and 9 for the longer texts", 27, d.lines)
        draw(full, photos(2), "en")
    }

    @Test fun `a long story goes on at the next page and loses nothing`() {
        val story = (1..160).joinToString("\n") { "Satz $it" } + "\n\n" + (1..400).joinToString(" ") { "Wort$it" }
        val d = draw(full.copy(whatHappened = story, witnesses = "w".repeat(3000)), name = "long")
        fits(d)
        val all = d.words.joinToString("").replace("\n", " ")
        for (i in 1..160) assertTrue("Satz $i", Regex("Satz $i\\b") in all)
        for (i in 1..400) assertTrue("Wort$i", Regex("Wort$i\\b") in all)
        assertEquals(3000, Regex("w{5,}").findAll(all.replace(" ", "")).sumOf { it.value.length })
    }

    @Test fun `any number of photos fits, each one upright and in its shape`() {
        for (n in 0..9) fits(draw(full, photos(n)))
        val page = draw(empty, photos(2), "photos").pages.last()
        // The first is wide, the second was taken upright: its red corner moved to the right.
        fun at(x: Float, y: Float) = page.getPixel((x * 2).toInt(), (y * 2).toInt()).let { c -> mapOf("red" to Color.red(c), "green" to Color.green(c), "blue" to Color.blue(c)).maxBy { it.value }.key.takeIf { c != Color.WHITE } }
        val top = ink(page).first { y -> page.getPixel(36 * 2 + 20, y).let { Color.red(it) > 200 && Color.green(it) < 80 } } / 2f
        assertEquals("red", at(46f, top + 10))
        assertEquals("green", at(36f + 200, top + 10))
        assertEquals("blue", at(46f, top + 150))
        assertEquals("nothing below the wide photo", null, at(46f, top + 200))
        val second = 36f + (AccidentPdf.WIDTH - 72 - 14) / 2 + 14
        assertEquals("blue", at(second + 10, top + 10))
        assertEquals("red", at(second + 170, top + 10))
        assertEquals("green", at(second + 170, top + 240))
    }

    @Test fun `a photo that cannot be read leaves its place empty`() {
        val broken = File(context.cacheDir, "broken.jpg").apply { writeText("x") }
        val d = draw(full, listOf(broken) + photos(1))
        fits(d)
        assertTrue("Photo 1" in d.words.last() && "Photo 2" in d.words.last())
    }
}
