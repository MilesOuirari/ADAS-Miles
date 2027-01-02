package com.adasmiles.trip

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class TiltLimitTest {
    private val t = TiltLimit()
    private fun over(x: Float?) = t.run { update(x, 25); over }

    @Test fun `begins at the limit and ends two degrees below it`() {
        assertFalse(over(24.4f))
        assertTrue(over(24.8f)); assertEquals(25, t.degrees)
        assertTrue(over(23.7f))
        assertFalse(over(23.2f)); assertEquals(23, t.degrees)
        assertFalse(over(24.4f))
        assertTrue("to the other side too", over(-25f)); assertEquals(-25, t.degrees)
    }

    @Test fun `what is not known is not over`() {
        assertTrue(over(40f))
        assertFalse(over(null)); assertNull(t.degrees)
        assertFalse(over(Float.NaN)); assertNull(t.degrees)
        assertTrue(over(26f))
    }

    @Test fun `the number does not flicker`() {
        val s = Steady(5)
        assertEquals(listOf(10, 10, 15, 15, null, 10), listOf(11f, 13.4f, 13.6f, 11.6f, null, 12f).map(s::of))
    }
}
