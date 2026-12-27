package com.adasmiles.trip

import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import org.junit.Assert.assertEquals
import org.junit.Test

class ProRulesTest {
    private val day = 86_400_000L
    private val first = 1_800_000_000_000L

    private fun trial(now: Long, seen: Long = now) = ProRules.status(first, seen, now, false, null)

    @Test fun `trial lasts fourteen days`() {
        assertEquals(ProStatus(ProKind.TRIAL, 14), trial(first))
        assertEquals(ProStatus(ProKind.TRIAL, 14), trial(first + 1000))
        assertEquals(ProStatus(ProKind.TRIAL, 13), trial(first + day))
        assertEquals(ProStatus(ProKind.TRIAL, 1), trial(first + 14 * day - 1))
        assertEquals(ProStatus(ProKind.FREE, 0), trial(first + 14 * day))
        assertEquals(ProStatus(ProKind.FREE, 0), trial(first + 500 * day))
    }

    @Test fun `setting the clock back does not prolong the trial`() {
        assertEquals(ProStatus(ProKind.TRIAL, 4), trial(now = first + 2 * day, seen = first + 10 * day))
        assertEquals(ProStatus(ProKind.FREE), trial(now = first + 1 * day, seen = first + 20 * day))
        assertEquals("before the first start", ProStatus(ProKind.FREE), trial(now = first - 30 * day, seen = first))
        assertEquals("a corrected clock is no trick", ProKind.TRIAL, trial(now = first - 3600_000, seen = first).kind)
    }

    @Test fun `first start not known yet`() = assertEquals(ProStatus(ProKind.TRIAL, 14), ProRules.status(0, 0, first, false, null))

    @Test fun `subscription wins over everything`() {
        assertEquals(ProKind.SUBSCRIBED, ProRules.status(first, first + 900 * day, first + 900 * day, true, first + 950 * day).kind)
        assertEquals("wrong clock", ProKind.SUBSCRIBED, ProRules.status(first, first + 900 * day, 0, true, null).kind)
    }

    @Test fun `subscriber offline keeps Pro for fourteen days`() {
        val answer = first + 100 * day
        fun status(now: Long) = ProRules.status(first, now, now, true, null, confirmedAt = answer).kind
        assertEquals(ProKind.SUBSCRIBED, status(answer + 1))
        assertEquals(ProKind.SUBSCRIBED, status(answer + 14 * day))
        assertEquals(ProKind.FREE, status(answer + 14 * day + 1))
        assertEquals("clock set back by a month", ProKind.SUBSCRIBED, status(answer - 30 * day))
    }

    @Test fun `lapsed confirmation still leaves trial or pass`() {
        val now = first + 5 * day
        assertEquals(ProKind.TRIAL, ProRules.status(first, now, now, true, null, confirmedAt = now - 20 * day).kind)
    }

    @Test fun `pass counts down and ends`() {
        val start = first + 100 * day
        val until = start + 30 * day
        fun pass(now: Long, seen: Long = now) = ProRules.status(first, seen, now, false, until)
        assertEquals(ProStatus(ProKind.PASS, 30), pass(start))
        assertEquals(ProStatus(ProKind.PASS, 1), pass(until - 1))
        assertEquals(ProKind.FREE, pass(until).kind)
        assertEquals("clock set back after the end", ProKind.FREE, pass(start + day, seen = until + day).kind)
    }

    @Test fun `a clock that was absurdly wrong for a moment does not take away a paid pass`() {
        val now = first + 100 * day
        assertEquals("by weeks", ProStatus(ProKind.PASS, 30), ProRules.status(first, now + 40 * day, now, false, now + 30 * day))
        assertEquals(ProStatus(ProKind.PASS, 30), ProRules.status(first, now + 4000 * day, now, false, now + 30 * day))
    }
}
