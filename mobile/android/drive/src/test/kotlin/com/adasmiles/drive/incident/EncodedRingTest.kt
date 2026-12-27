package com.adasmiles.drive.incident

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class EncodedRingTest {
    private val second = 1_000_000L
    private fun EncodedRing.film(from: Int, count: Int, size: Int = 1000) = repeat(count) { i ->
        val n = from + i
        add(EncodedPicture(n * second / 10, n % 20 == 0, ByteArray(size)))
    }

    @Test fun `keeps the wanted time and starts with a key picture`() {
        val r = EncodedRing(30 * second, 100_000_000)
        r.film(0, 6007)
        val c = r.content()
        assertTrue(c.first().key)
        val length = c.last().micros - c.first().micros
        assertTrue("$length", length in 30 * second..32 * second)
        assertEquals(c.size * 1000, r.size)
        assertTrue(c.zipWithNext().all { (a, b) -> b.micros - a.micros == second / 10 })
    }

    @Test fun `waits for the first key picture`() {
        val r = EncodedRing(30 * second, 1_000_000)
        r.film(5, 15)
        assertEquals(0, r.content().size)
        r.film(20, 1)
        assertEquals(1, r.content().size)
    }

    @Test fun `memory is limited even if a picture is huge`() {
        val r = EncodedRing(30 * second, 50_000)
        r.film(0, 1000)
        assertTrue("${r.size}", r.size in 20_000..50_000)
        r.film(1000, 1, size = 80_000)
        assertTrue("${r.size}", r.size <= 50_000)
    }

    @Test fun `a restarted camera begins a new video`() {
        val r = EncodedRing(30 * second, 1_000_000)
        r.film(100, 50)
        r.film(0, 3)
        assertEquals(listOf(0L, second / 10, second / 5), r.content().map { it.micros })
    }
}
