package com.adasmiles.pack

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.file.Files
import kotlin.math.abs
import kotlin.random.Random

/** The network in the resources has made-up weights: convolutions, one of them depthwise, 32 and 64 pixels wide. */
class NetworkPackTest {
    private val names = listOf("net.tflite", "net.int8.tflite", "net_large.tflite")
    private val files = names.associateWith { javaClass.getResourceAsStream("/$it")!!.readBytes() }

    private fun unpack(pack: ByteArray): Map<String, ByteArray> {
        val out = mutableMapOf<String, ByteArrayOutputStream>()
        NetworkPack.unpack(pack) { name -> ByteArrayOutputStream().also { out[name] = it } }
        return out.mapValues { it.value.toByteArray() }
    }

    /** Largest change of a weight, relative to the largest weight of its channel. */
    private fun change(before: ByteArray, after: ByteArray): Float {
        assertEquals(before.size, after.size)
        fun at(f: ByteArray, i: Int) = Packer.floatOf(ByteBuffer.wrap(f).order(ByteOrder.LITTLE_ENDIAN).getShort(i).toInt())
        val rest = after.copyOf()
        val worst = Weights.of(before).maxOf { w ->
            before.copyInto(rest, w.at, w.at, w.at + w.length)
            val n = w.length / 2
            (0 until n).groupBy { w.channelOf(it, n) }.values.maxOf { channel ->
                channel.maxOf { abs(at(before, w.at + 2 * it) - at(after, w.at + 2 * it)) } / channel.maxOf { abs(at(before, w.at + 2 * it)) }
            }
        }
        assertArrayEquals("everything else is the same", before, rest)
        return worst
    }

    @Test fun `three files share their weights`() {
        val pack = Packer.pack(files)
        assertTrue("${pack.size} bytes", pack.size < 0.55 * files.values.sumOf { it.size })
        val back = unpack(pack)
        assertEquals(names, back.keys.toList())
        assertArrayEquals("8 bits come back exactly", files["net.int8.tflite"], back["net.int8.tflite"])
        for (n in listOf("net.tflite", "net_large.tflite")) assertTrue(n, change(files.getValue(n), back.getValue(n)) in 1e-6f..1 / 1500f)
    }

    @Test fun `length and checksum are those of the files that come out`() {
        val pack = Packer.pack(files)
        val out = mutableMapOf<String, ByteArrayOutputStream>()
        val sums = NetworkPack.unpack(pack) { name -> ByteArrayOutputStream().also { out[name] = it } }
        assertEquals(files.values.sumOf { it.size.toLong() }, NetworkPack.room(pack))
        assertEquals(out.mapValues { Sum.of(it.value.toByteArray()) }, sums)
        assertTrue("the floats have changed a little, the 8 bits have not", sums["net.int8.tflite"] == Sum.of(files.getValue("net.int8.tflite")) &&
            sums["net.tflite"] != Sum.of(files.getValue("net.tflite")))
        val file = File(Files.createTempDirectory("sum").toFile(), "x").apply { writeBytes(files.getValue("net.tflite")) }
        assertEquals(Sum.of(files.getValue("net.tflite")), Sum.of(file))
        file.appendBytes(byteArrayOf(1))
        assertTrue(Sum.of(files.getValue("net.tflite")) != Sum.of(file))
        assertThrows(IOException::class.java) { NetworkPack.room(byteArrayOf(1, 2, 3)) }
    }

    @Test fun `weights are found where they are`() {
        val shapes = listOf(listOf(128, 1, 1, 16), listOf(1, 7, 7, 128), listOf(64, 1, 1, 128))
        for ((name, file) in files) {
            val w = Weights.of(file)
            // 2048 numbers with 8 bits are too few to be worth it.
            assertEquals(name, if ("int8" in name) shapes.drop(1) else shapes.filter { it.reduce(Int::times) * 2 >= 4096 }, w.map { it.shape }.sortedBy { shapes.indexOf(it) })
            assertTrue(name, w.zipWithNext().all { (a, b) -> a.at + a.length <= b.at } && w.last().at + w.last().length <= file.size)
        }
        assertThrows(IllegalArgumentException::class.java) { Weights.of(ByteArray(100)) }
    }

    @Test fun `floats alone keep their exactness too`() {
        val one = mapOf("net.tflite" to files.getValue("net.tflite"))
        val pack = Packer.pack(one)
        assertTrue("${pack.size} bytes", pack.size < 0.85 * one.values.first().size)
        assertTrue(change(one.values.first(), unpack(pack).values.first()) < 1 / 1500f)
    }

    @Test fun `16-bit floats`() {
        for (h in 0..0xffff) if (h and 0x7c00 != 0x7c00) assertEquals(h, NetworkPack.halfOf(Packer.floatOf(h)))
        assertEquals("1", 0x3c00, NetworkPack.halfOf(1f))
        assertEquals("ties go to the even one", 0x3c00, NetworkPack.halfOf(1 + 1 / 2048f))
        assertEquals(0x3c02, NetworkPack.halfOf(1 + 3 / 2048f))
        assertEquals("the next power of two", 0x4000, NetworkPack.halfOf(1.99999f))
        assertEquals("largest", 0x7bff, NetworkPack.halfOf(65504f))
        assertEquals("too large", 0xfc00, NetworkPack.halfOf(-1e6f))
        assertEquals("too small", 0x8000, NetworkPack.halfOf(-1e-9f))
    }

    @Test fun `a damaged pack is an error, never a crash or an endless file`() {
        val pack = Packer.pack(files)
        for (n in listOf(0, 3, 8, 100, pack.size / 2, pack.size - 1)) assertThrows("$n bytes", IOException::class.java) { unpack(pack.copyOf(n)) }
        val random = Random(1)
        var refused = 0
        repeat(2000) {
            val p = pack.copyOf()
            // The numbers that say where everything is lie at the start and between the weights.
            repeat(3) { p[if (random.nextBoolean()) random.nextInt(40) else random.nextInt(p.size)] = random.nextInt().toByte() }
            var written = 0L
            try {
                NetworkPack.unpack(p) { object : java.io.OutputStream() {
                    override fun write(b: Int) { written++ }
                    override fun write(b: ByteArray, off: Int, len: Int) { written += len }
                } }
            } catch (_: IOException) { refused++ }
            assertTrue("$written bytes", written < 100L * pack.size)
        }
        assertTrue("$refused", refused > 100)
    }

    @Test fun `no file outside of the folder`() {
        for (n in listOf("../net.tflite", "a/net.tflite")) {
            assertThrows(n, IOException::class.java) { Packer.pack(mapOf(n to files.getValue("net.tflite"))) }
        }
    }

    @Test fun `small networks stay as they are`() {
        val from = Files.createTempDirectory("from").toFile()
        val to = Files.createTempDirectory("to").toFile()
        files.forEach { (name, data) -> File(from, name).writeBytes(data) }
        File(to, "old.pack").writeText("from the last build")
        Packer.main(arrayOf(to.path) + from.listFiles()!!.map { it.path })
        assertEquals(names.toSet(), to.list()!!.toSet())
        assertArrayEquals(files["net_large.tflite"], File(to, "net_large.tflite").readBytes())
    }
}
