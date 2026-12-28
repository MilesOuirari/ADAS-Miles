package com.adasmiles.drive.models

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.pack.Packer
import org.junit.Assert.assertArrayEquals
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
    private val packaged = mutableMapOf("users.tflite" to ByteArray(300) { 3 }, "yolox_nano.tflite" to ByteArray(100) { 1 }, "signs.tflite" to ByteArray(200) { 2 })
    private var copies = 0
    private var broken: String? = null
    private var free = 1L shl 40
    private fun store(version: String) = ModelStore(folder, version, { packaged.keys.toList() }, { free }) {
        copies++
        if (it == broken) throw IOException("cannot read $it")
        ByteArrayInputStream(packaged[it])
    }

    @Test fun `models are sorted from quick to exact and copied once per version`() {
        val m = store("1.0").prepare()
        assertEquals(listOf("yolox_nano.tflite", "users.tflite"), m.detectors.map { File(it).name })
        assertEquals("signs.tflite", File(m.signs).name)
        assertEquals(m, store("1.0").prepare())
        assertEquals(3, copies)
        packaged["yolox_nano.tflite"] = ByteArray(120) { 9 }
        store("1.1").prepare()
        assertEquals(6, copies)
        assertEquals(9, File(folder, "yolox_nano.tflite").readBytes()[0].toInt())
        packaged["users_large.tflite"] = ByteArray(300)
        assertEquals(listOf("yolox_nano.tflite", "users.tflite", "users_large.tflite"), store("1.2").prepare().detectors.map { File(it).name })
    }

    @Test fun `files for single chips and other networks are no detectors`() {
        for (n in listOf("users.int8.tflite", "users.SM8750.tflite", "road.tflite", "signs_read.tflite")) packaged[n] = ByteArray(5)
        val m = store("1").prepare()
        assertEquals(listOf("yolox_nano.tflite", "users.tflite"), m.detectors.map { File(it).name })
        assertEquals(setOf("yolox_nano.tflite", "users.tflite", "road.tflite", "signs.tflite", "signs_read.tflite"), m.networks.map { File(it).name }.toSet())
        assertTrue("beside the network, where the core looks", File(folder, "users.int8.tflite").isFile && File(folder, "users.SM8750.tflite").isFile)
    }

    @Test fun `a pack becomes files again`() {
        val files = listOf("net.tflite", "net.int8.tflite").associateWith { File("../pack/src/test/resources/$it").readBytes() }
        packaged["net.pack"] = Packer.pack(files)
        val m = store("1").prepare()
        assertTrue(m.networks.any { it.endsWith("/net.tflite") } && m.networks.none { "int8" in it || it.endsWith(".pack") })
        assertArrayEquals(files["net.int8.tflite"], File(folder, "net.int8.tflite").readBytes())
        assertEquals(files["net.tflite"]!!.size, File(folder, "net.tflite").readBytes().size)
        assertEquals(m, store("1").prepare())
        assertEquals("not again", 4, copies)
        File(folder, "net.int8.tflite").delete()
        store("1").prepare()
        assertTrue("one file was missing", File(folder, "net.int8.tflite").isFile)

        val before = packaged.toMap()
        packaged.clear()
        packaged["net.pack"] = before.getValue("net.pack").copyOf(1000)
        packaged += before - "net.pack"
        assertTrue("the rest does not suffer from a damaged pack", store("2").prepare().run { networks.none { it.endsWith("/net.tflite") } && detectors.size == 2 })
    }

    @Test fun `an interrupted copy is repeated`() {
        broken = "signs.tflite"
        val m = store("1").prepare()
        assertEquals("the others can be used already", 2, m.detectors.size)
        assertEquals("", m.signs)
        broken = null
        assertTrue(store("1").prepare().signs.isNotEmpty())
        assertFalse(folder.list()!!.any { it.endsWith(".part") })
    }

    @Test fun `a file that disappeared comes back`() {
        store("1").prepare()
        File(folder, "users.tflite").delete()
        assertEquals(2, store("1").prepare().detectors.size)
    }

    @Test fun `a damaged file is made again`() {
        val files = listOf("net.tflite", "net.int8.tflite").associateWith { File("../pack/src/test/resources/$it").readBytes() }
        packaged["net.pack"] = Packer.pack(files)
        store("1").prepare()
        val net = File(folder, "net.int8.tflite")
        net.writeBytes(net.readBytes().copyOf(1000))
        store("1").prepare()
        assertArrayEquals(files["net.int8.tflite"], net.readBytes())
        assertEquals("only this part of the package", 5, copies)
        // It cannot be made again: better no network than half of one.
        net.writeBytes(ByteArray(10))
        broken = "net.pack"
        assertTrue(store("1").prepare().networks.none { it.endsWith("/net.tflite") })
        assertFalse(net.exists())
        broken = null
        assertTrue(store("1").prepare().networks.any { it.endsWith("/net.tflite") })
    }

    @Test fun `what comes out of the package wrongly is not used`() {
        val good = Packer.pack(mapOf("net.tflite" to File("../pack/src/test/resources/net.tflite").readBytes()))
        packaged["net.pack"] = good.copyOf().also { it[good.size / 2] = (it[good.size / 2] + 1).toByte() }
        assertTrue(store("1").prepare().networks.none { it.endsWith("/net.tflite") })
        assertFalse("no room lost", folder.list()!!.any { "net" in it && "yolox" !in it })
        packaged["net.pack"] = good
        assertTrue(store("1").prepare().networks.any { it.endsWith("/net.tflite") })
    }

    @Test fun `a full phone gets the small network and the others later`() {
        packaged["net.pack"] = Packer.pack(mapOf("net.tflite" to File("../pack/src/test/resources/net.tflite").readBytes()))
        packaged -= "users.tflite"
        free = 10_000_000
        val store = store("1")
        val m = store.prepare()
        assertEquals(listOf("yolox_nano.tflite"), m.detectors.map { File(it).name })
        assertTrue(m.signs.isNotEmpty() && m.networks.none { it.endsWith("/net.tflite") } && store.lacksRoom)
        val before = copies
        store.prepare()
        assertEquals("only the missing one is tried again", before + 1, copies)
        free = 1L shl 40
        assertTrue(store.prepare().networks.any { it.endsWith("/net.tflite") } && !store.lacksRoom)
        free = 10
        assertEquals("nothing at all, and no crash", ModelPaths(emptyList(), ""), store("2").prepare())
    }

    @Test fun `without models nothing breaks`() {
        packaged.clear()
        assertEquals(ModelPaths(emptyList(), ""), store("1").prepare())
    }

    @Test fun `large pictures only for quick phones`() {
        val m = ModelPaths(emptyList(), "", listOf("/m/scene.tflite", "/m/users.tflite", "/m/users_large.tflite"))
        assertEquals("/m/users_large.tflite", m.sized("users") { 6f })
        assertEquals("too slow", "/m/users.tflite", m.sized("users") { 12f })
        assertEquals("not tried yet", "/m/users.tflite", m.sized("users") { null })
        assertEquals("only one size", "/m/scene.tflite", m.sized("scene") { 1f })
        val both = m.copy(networks = m.networks + "/m/scene_large.tflite")
        assertEquals("the road users decide", "/m/scene_large.tflite", both.sized("scene") { if ("users" in it) 6f else 15f })
        assertEquals("the road users decide", "/m/scene.tflite", both.sized("scene") { if ("users" in it) 15f else 6f })
        assertEquals(null, m.sized("facing") { 1f })
        assertEquals("not fast enough for large pictures", Float.MAX_VALUE, ModelPaths.time("/m/users_large.tflite") { 12f })
        assertEquals(12f, ModelPaths.time("/m/users.tflite") { 12f })
        assertEquals(null, ModelPaths.time("/m/users.tflite") { null })
        assertEquals("nobody knows it: too slow", Float.MAX_VALUE, ModelPaths.time("/m/users_large.tflite") { null })
    }

    @Test fun `size of the detector follows the speed of the phone`() {
        assertEquals("one model", 0, DetectorChoice.next(1, null, null, 1))
        assertEquals("no model", 0, DetectorChoice.next(0, 3, 10f, 2))
        assertEquals("first drive: the middle one", 1, DetectorChoice.next(3, null, null, 1))
        assertEquals("too slow", 0, DetectorChoice.next(3, 1, 230f, 1))
        assertEquals("too hot", 1, DetectorChoice.next(3, 2, 80f, 0))
        assertEquals("quick", 2, DetectorChoice.next(3, 1, 30f, 2))
        assertEquals("already the largest", 2, DetectorChoice.next(3, 2, 30f, 2))
        assertEquals("already the smallest", 0, DetectorChoice.next(3, 0, 300f, 0))
        assertEquals("fits", 1, DetectorChoice.next(3, 1, 80f, 2))
        assertEquals("models were removed in an update", 1, DetectorChoice.next(2, 5, Float.NaN, 1))
        // What was too slow is not tried again and again.
        assertEquals(0, DetectorChoice.next(2, DetectorChoice.next(2, 1, 230f, 1), 80f, 2))
    }
    @Test fun `measured times decide before guesses`() {
        assertEquals("both quick: the exact one", 1, DetectorChoice.next(2, null, null, 1, listOf(2f, 5f)))
        assertEquals("the exact one is too slow", 0, DetectorChoice.next(2, 1, 40f, 2, listOf(8f, 65f)))
        assertEquals("a phone of the middle class still sees lights and directions", 1, DetectorChoice.next(2, 1, 180f, 1, listOf(47f, 60f)))
        assertEquals("both slow", 0, DetectorChoice.next(2, null, null, 1, listOf(50f, 200f)))
        assertEquals("the drive was slower than the trial", 0, DetectorChoice.next(2, 1, 230f, 1, listOf(2f, 5f)))
        assertEquals("too hot", 0, DetectorChoice.next(2, 1, 60f, 0, listOf(2f, 5f)))
        assertEquals("one is not tried yet", 1, DetectorChoice.next(2, null, null, 1, listOf(50f, null)))
        assertEquals("large pictures never without a measurement", 1, DetectorChoice.next(3, 1, 30f, 2, listOf(null, null, Float.MAX_VALUE)))
    }
    @Test fun `what was too much in a drive comes back only when there is time for it`() {
        val times = listOf(20f, 35f)
        assertEquals("would be too slow again", 0, DetectorChoice.next(2, 0, 180f, 2, times))
        assertEquals("the phone was only busy that day", 1, DetectorChoice.next(2, 0, 70f, 2, times))
        assertEquals("still hot", 0, DetectorChoice.next(2, 0, 70f, 0, times))
        assertEquals("nothing is known about that drive", 1, DetectorChoice.next(2, 0, null, 1, times))
        assertEquals("first drive after the trial: now there is a chip for it", 2, DetectorChoice.next(3, 1, 95f, 1, listOf(8f, 4f, 9f)))
    }
}
