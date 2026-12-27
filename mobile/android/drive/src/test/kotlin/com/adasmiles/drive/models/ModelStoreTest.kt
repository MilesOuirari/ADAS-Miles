package com.adasmiles.drive.models

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.nio.file.Files

@RunWith(AndroidJUnit4::class)
class ModelStoreTest {
    private val folder = File(Files.createTempDirectory("m").toFile(), "models")
    private val packaged = mutableMapOf("road_l.onnx" to ByteArray(300) { 3 }, "road_s.onnx" to ByteArray(100) { 1 }, "signs.onnx" to ByteArray(200) { 2 })
    private var copies = 0
    private var broken: String? = null
    private fun store(version: String) = ModelStore(folder, version, { packaged.keys.toList() }) {
        copies++
        if (it == broken) throw IOException("cannot read $it")
        ByteArrayInputStream(packaged[it])
    }

    @Test fun `models are sorted by size and copied once per version`() {
        val m = store("1.0").prepare()
        assertEquals(listOf("road_s.onnx", "road_l.onnx"), m.detectors.map { File(it).name })
        assertEquals("signs.onnx", File(m.signs).name)
        assertEquals(m, store("1.0").prepare())
        assertEquals(3, copies)
        packaged["road_s.onnx"] = ByteArray(120) { 9 }
        store("1.1").prepare()
        assertEquals(6, copies)
        assertEquals(9, File(folder, "road_s.onnx").readBytes()[0].toInt())
    }

    @Test fun `an interrupted copy is repeated`() {
        broken = "signs.onnx"
        val m = store("1").prepare()
        assertEquals("the others can be used already", 2, m.detectors.size)
        assertEquals("", m.signs)
        broken = null
        assertTrue(store("1").prepare().signs.isNotEmpty())
        assertFalse(folder.list()!!.any { it.endsWith(".part") })
    }

    @Test fun `a file that disappeared comes back`() {
        store("1").prepare()
        File(folder, "road_l.onnx").delete()
        assertEquals(2, store("1").prepare().detectors.size)
    }

    @Test fun `without models nothing breaks`() {
        packaged.clear()
        assertEquals(ModelPaths(emptyList(), ""), store("1").prepare())
    }

    @Test fun `size of the detector follows the speed of the phone`() {
        assertEquals("one model", 0, DetectorChoice.next(1, null, null, 1))
        assertEquals("no model", 0, DetectorChoice.next(0, 3, 10f, 2))
        assertEquals("first drive: the middle one", 1, DetectorChoice.next(3, null, null, 1))
        assertEquals("too slow", 0, DetectorChoice.next(3, 1, 150f, 1))
        assertEquals("too hot", 1, DetectorChoice.next(3, 2, 80f, 0))
        assertEquals("quick", 2, DetectorChoice.next(3, 1, 30f, 2))
        assertEquals("already the largest", 2, DetectorChoice.next(3, 2, 30f, 2))
        assertEquals("already the smallest", 0, DetectorChoice.next(3, 0, 300f, 0))
        assertEquals("fits", 1, DetectorChoice.next(3, 1, 80f, 2))
        assertEquals("models were removed in an update", 1, DetectorChoice.next(2, 5, Float.NaN, 1))
        // What was too slow is not tried again and again.
        assertEquals(0, DetectorChoice.next(2, DetectorChoice.next(2, 1, 150f, 1), 80f, 2))
    }
}
