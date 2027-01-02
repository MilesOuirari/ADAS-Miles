package com.adasmiles.drive.offroad

import com.adasmiles.drive.offroad.NumberFile.Companion.number
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import java.io.File
import java.nio.file.Files
import java.util.Locale
import kotlin.random.Random

class NumberFileTest {
    private val folder: File = Files.createTempDirectory("numbers").toFile()
    @After fun tidy() { folder.deleteRecursively() }

    private fun text(v: Double, decimals: Int) = StringBuilder().number(v, decimals).toString()

    @Test fun `numbers are written as Java would do it`() {
        val r = Random(1)
        for (d in 0..8) repeat(2000) {
            val v = r.nextDouble(-1.0, 1.0) * Math.pow(10.0, r.nextInt(-9, 7).toDouble())
            val wanted = "%.${d}f".format(Locale.ROOT, v)
            // Exactly in the middle the two may differ.
            assertEquals("$v", wanted.toDouble(), text(v, d).toDouble(), 1.0001 * Math.pow(10.0, -d.toDouble()) * 1e-3)
            assertEquals(wanted.substringAfter('.', "").length, text(v, d).substringAfter('.', "").length)
        }
        assertEquals(listOf("0.000", "0.000", "-0.001", "nan", "inf", "-inf", "1.0E12"),
            listOf(0.0, -0.0001, -0.0006, Double.NaN, Double.POSITIVE_INFINITY, Double.NEGATIVE_INFINITY, 1e12).map { text(it, 3) })
    }

    @Test fun `every table has as many numbers as columns`() {
        for (t in Table.entries) assertEquals(t.file, t.columns.split(',').size, t.decimals.size + 1)
    }

    @Test fun `a line without an end is cut off`() {
        val f = File(folder, "pressure.csv")
        NumberFile(folder, Table.PRESSURE).use { it.add(1_000_001, doubleArrayOf(1000.0)); it.add(2_500_000, doubleArrayOf(1000.5)) }
        assertEquals("t,hpa\n1.000001,1000.0000\n2.500000,1000.5000\n", f.readText())
        val whole = f.readText()
        for (cut in 0..whole.length) {
            f.writeText(whole.take(cut))
            val last = NumberFile.repair(f)
            assertEquals("cut at $cut", whole.take(cut).substringBeforeLast('\n', "").let { if (it.isEmpty()) "" else it + "\n" }, f.readText())
            if (cut < 25) assertNull("cut at $cut", last) else assertEquals(if (cut < whole.length) 1.000001 else 2.5, last!!, 0.0)
        }
    }
}
