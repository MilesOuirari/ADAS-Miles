package com.adasmiles.trip

import com.adasmiles.contracts.*
import com.adasmiles.trip.ChainDamage.Kind.*
import com.adasmiles.trip.LogbookReport.Field
import com.adasmiles.trip.LogbookReport.Note
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.Instant

class LogbookTest {
    private val hour = 3_600_000L
    private val day = 24 * hour
    private val monday = Instant.parse("2026-03-02T07:15:00Z").toEpochMilli()
    private val car = CarProfile(id = 7, name = "Golf; \"blau\"", plate = "B-AM 123")
    private val visit = BusinessDetails("Müller GmbH, Köln", "Angebot besprechen", "Frau Müller", "über Bonn wegen Sperrung")

    private fun trip(
        id: Long, start: Long = monday + (id - 1) * day, km: Double = 20.0, odometer: Double? = 1000 + (id - 1) * 20.0,
        purpose: TripPurpose = TripPurpose.OPEN, business: BusinessDetails = BusinessDetails(), note: String = "",
    ) = TripRecord(
        id, 7, start, start + hour / 2, "Europe/Berlin", TripTotals(distanceM = km * 1000), startPlace = "Bonn", endPlace = "Köln",
        odometerStartKm = odometer, odometerEndKm = odometer?.plus(km), purpose = purpose, business = business, note = note,
    )

    private fun chain(vararg written: Pair<TripRecord, Long>) = written.fold(emptyList<LogbookEntry>()) { all, (t, at) -> all + Logbook.append(all.lastOrNull(), t, car, at) }
    private fun simple(n: Int) = chain(*(1L..n).map { trip(it) to monday + it * day }.toTypedArray())

    // Chain

    @Test fun `entries are numbered and linked`() {
        val c = simple(3)
        assertEquals(listOf(1L, 2L, 3L), c.map { it.sequence })
        assertEquals("", c[0].previousHash)
        assertEquals(c[0].hash, c[1].previousHash)
        assertTrue(c.all { it.hash.matches(Regex("[0-9a-f]{64}")) })
        assertNull(Logbook.firstDamaged(c))
        assertNull(Logbook.firstDamaged(emptyList()))
    }

    @Test fun `hash is SHA-256 over the documented text`() {
        val e = simple(1).single()
        val text = "1\n1\n${e.writtenMillis}\n\n${e.content}"
        val expected = java.math.BigInteger(1, java.security.MessageDigest.getInstance("SHA-256").digest(text.toByteArray(Charsets.UTF_8))).toString(16).padStart(64, '0')
        assertEquals(expected, e.hash)
    }

    @Test fun `content is canonical`() {
        assertEquals(
            """
            miles-logbook=1
            car=7
            carName=Golf; "blau"
            plate=B-AM 123
            start=2026-03-02T08:15:00+01:00
            end=2026-03-02T08:45:00+01:00
            odometerStart=1000.0
            odometerEnd=1020.0
            distance=20.0
            purpose=BUSINESS
            from=Bonn
            to=Köln
            destination=Müller GmbH, Köln
            reason=Angebot besprechen
            partner=Frau Müller
            detour=über Bonn wegen Sperrung
            note=a\nb\\n=c
            """.trimIndent(),
            chain(trip(1, purpose = TripPurpose.BUSINESS, business = visit, note = "a\r\nb\\n=c") to monday).single().content,
        )
    }

    @Test fun `content survives reading`() {
        val f = chain(trip(1, purpose = TripPurpose.BUSINESS, business = visit, note = "a\nb\\n=c\\") to monday).single().facts!!
        assertEquals(visit, f.business)
        assertEquals("a\nb\\n=c\\", f.note)
        assertEquals("2026-03-02T08:15+01:00", f.start.toString())
        assertEquals(1020.0, f.odometerEndKm!!, 0.0)
        assertEquals("Müller GmbH, Köln", f.destination)
    }

    @Test fun `every changed part of an entry is noticed`() {
        val c = simple(4)
        val e = c[1]
        for (bad in listOf(
            e.copy(content = e.content.replace("distance=20.0", "distance=2.0")), e.copy(writtenMillis = e.writtenMillis - day), e.copy(tripId = 99),
            e.copy(hash = c[2].hash), e.copy(previousHash = c[2].hash),
        )) assertEquals(2L, Logbook.firstDamaged(c.toMutableList().apply { set(1, bad) }))
    }

    @Test fun `a changed entry with a new hash of its own breaks the next one`() {
        val c = simple(4)
        val forged = Logbook.append(c[0], trip(2, km = 1.0), car, c[1].writtenMillis)
        assertEquals(listOf(ChainDamage(DETACHED, 3)), Logbook.damage(listOf(c[0], forged, c[2], c[3])))
    }

    @Test fun `removed entries are named`() {
        val c = simple(5)
        assertEquals(listOf(ChainDamage(MISSING, 1)), Logbook.damage(c.drop(1)))
        assertEquals(listOf(ChainDamage(MISSING, 3)), Logbook.damage(c - c[2]))
        assertEquals(listOf(ChainDamage(MISSING, 2), ChainDamage(MISSING, 3)), Logbook.damage(listOf(c[0], c[3], c[4])))
    }

    @Test fun `a cut off end is noticed with the entry of an earlier export`() {
        val c = simple(5)
        assertNull(Logbook.firstDamaged(c.take(3)))
        assertEquals(listOf(ChainDamage(MISSING, 5)), Logbook.damage(c.take(3), known = c.last()))
        assertEquals(emptyList<ChainDamage>(), Logbook.damage(c, known = c[2]))
        val rewritten = (1L..5L).fold(emptyList<LogbookEntry>()) { all, i -> all + Logbook.append(all.lastOrNull(), trip(i, km = 5.0), car, monday + i * day) }
        assertNull("a chain written anew is consistent in itself", Logbook.firstDamaged(rewritten))
        assertEquals(listOf(ChainDamage(CHANGED, 5)), Logbook.damage(rewritten, known = c.last()))
    }

    @Test fun `exchanged and repeated entries are noticed`() {
        val c = simple(4)
        val swapped = Logbook.damage(listOf(c[0], c[2], c[1], c[3]))
        assertEquals(setOf(MOVED), swapped.map { it.kind }.toSet())
        assertEquals(2L, swapped.minOf { it.sequence })
        assertEquals(listOf(ChainDamage(MOVED, 2)), Logbook.damage(listOf(c[0], c[1], c[1], c[2], c[3])))
    }

    @Test fun `a huge gap does not fill the memory`() {
        val c = simple(2)
        assertTrue(Logbook.damage(listOf(c[0], c[1].copy(sequence = Long.MAX_VALUE))).size < 200)
    }

    // Report

    @Test fun `private trips keep kilometres only`() {
        for (p in listOf(TripPurpose.PRIVATE, TripPurpose.PRACTICE)) {
            val e = chain(trip(1, purpose = p, business = visit, note = "Arzt") to monday).single()
            for (secret in listOf("Bonn", "Köln", "Müller", "Arzt")) assertFalse(secret in e.content)
            assertEquals(20.0, e.facts!!.distanceKm, 0.0)
        }
    }

    @Test fun `history shows what changed and when`() {
        val c = chain(
            trip(1) to monday + hour, trip(2) to monday + day + hour,
            trip(1, purpose = TripPurpose.BUSINESS, business = visit) to monday + 2 * day,
            trip(1, purpose = TripPurpose.BUSINESS, business = visit.copy(reason = "Vertrag")) to monday + 3 * day,
        )
        val r = LogbookReport.of(c)
        assertEquals(listOf(1L, 2L), r.rows.map { it.entry.tripId })
        val first = r.rows[0]
        assertEquals(monday + hour, first.recordedMillis)
        assertEquals(monday + 3 * day, first.changedMillis)
        assertEquals("Vertrag", first.facts.business.reason)
        assertTrue(LogbookReport.Change(monday + 2 * day, Field.PURPOSE, "OPEN", "BUSINESS") in first.changes)
        assertTrue(LogbookReport.Change(monday + 3 * day, Field.REASON, "Angebot besprechen", "Vertrag") in first.changes)
        assertNull(r.rows[1].changedMillis)
        assertEquals(c.last(), r.last)
    }

    @Test fun `a trip that became private does not show its places in the history`() {
        val c = chain(trip(1, purpose = TripPurpose.BUSINESS, business = visit) to monday, trip(1, purpose = TripPurpose.PRIVATE) to monday + day)
        assertEquals(listOf(Field.PURPOSE), LogbookReport.of(c).rows.single().changes.map { it.field })
        val csv = Logbook.csv(c, true)
        for (secret in listOf("Köln", "Müller", "Angebot")) assertFalse(secret in csv)
    }

    @Test fun `reason within seven calendar days is in time`() {
        fun notes(written: String) = LogbookReport.of(
            chain(trip(1) to monday + hour, trip(1, purpose = TripPurpose.BUSINESS, business = visit) to Instant.parse(written).toEpochMilli()),
        ).rows.single().notes
        assertEquals(emptyList<Note>(), notes("2026-03-09T22:59:00Z"))
        assertEquals("one minute into the eighth day in Germany", listOf(Note.LATE_REASON), notes("2026-03-09T23:01:00Z"))
    }

    @Test fun `later corrections do not make a timely reason late`() {
        val r = LogbookReport.of(chain(trip(1, purpose = TripPurpose.BUSINESS, business = visit) to monday + hour, trip(1, purpose = TripPurpose.BUSINESS, business = visit.copy(partner = "Herr Maier")) to monday + 30 * day))
        assertFalse(Note.LATE_REASON in r.rows.single().notes)
        assertEquals(listOf(Field.PARTNER), r.rows.single().changes.map { it.field })
    }

    @Test fun `missing details are named`() {
        fun notes(t: TripRecord) = LogbookReport.of(chain(t to monday + hour)).rows.single().notes
        assertEquals(listOf(Note.OPEN_PURPOSE), notes(trip(1)))
        assertEquals(emptyList<Note>(), notes(trip(1, purpose = TripPurpose.COMMUTE)))
        assertEquals(listOf(Note.NO_REASON, Note.NO_PARTNER), notes(trip(1, purpose = TripPurpose.BUSINESS)))
        assertEquals(listOf(Note.NO_DESTINATION), notes(trip(1, purpose = TripPurpose.BUSINESS, business = visit.copy(destination = " ")).copy(endPlace = "")))
        assertEquals(listOf(Note.NO_ODOMETER), notes(trip(1, odometer = null, purpose = TripPurpose.PRIVATE)))
    }

    @Test fun `gaps of the odometer are shown and summed`() {
        val r = LogbookReport.of(
            chain(
                trip(1, purpose = TripPurpose.PRIVATE) to monday + hour,
                trip(2, odometer = 1032.4, purpose = TripPurpose.PRIVATE) to monday + day + hour,      // 12.4 km not recorded
                trip(3, odometer = 1052.9, purpose = TripPurpose.PRIVATE) to monday + 2 * day + hour,  // rounding
                trip(4, odometer = 1060.0, purpose = TripPurpose.PRIVATE) to monday + 3 * day + hour,  // lower than before
            ),
        )
        assertEquals(listOf(null, 12.4, null, -12.9), r.rows.map { it.gapKm?.let { g -> Math.round(g * 10) / 10.0 } })
        assertEquals(12.4, r.missingKm, 1e-6)
        assertEquals(listOf(emptyList(), listOf(Note.KM_MISSING), emptyList(), listOf(Note.KM_BACKWARDS)), r.rows.map { it.notes })
    }

    @Test fun `rows follow the drives, not the time of writing`() {
        val r = LogbookReport.of(chain(trip(2) to monday + 5 * day, trip(1) to monday + 6 * day))
        assertEquals(listOf(1L, 2L), r.rows.map { it.entry.tripId })
        assertEquals(listOf(1, 2), r.rows.map { it.number })
    }

    @Test fun `totals per purpose`() {
        val r = LogbookReport.of(
            chain(
                trip(1, purpose = TripPurpose.BUSINESS, business = visit) to monday + hour, trip(2, purpose = TripPurpose.PRIVATE, km = 5.0) to monday + 2 * day,
                trip(3, purpose = TripPurpose.BUSINESS, business = visit, km = 30.5) to monday + 3 * day,
            ),
        )
        assertEquals(listOf(LogbookReport.Total(TripPurpose.PRIVATE, 1, 5.0), LogbookReport.Total(TripPurpose.BUSINESS, 2, 50.5)), r.totals)
        assertEquals(55.5, r.totalKm, 1e-9)
    }

    @Test fun `clock set back and damage are noted`() {
        val back = chain(trip(1) to monday + 10 * day, trip(2) to monday + 2 * day)
        assertEquals(listOf(false, true), LogbookReport.of(back).rows.map { Note.CLOCK_CHANGED in it.notes })
        val c = simple(2)
        val bad = listOf(c[0].copy(content = c[0].content.replace("20.0", "10.0")), c[1])
        assertEquals(listOf(true, false), LogbookReport.of(bad).rows.map { Note.DAMAGED in it.notes })
    }

    @Test fun `garbage instead of content does not crash`() {
        val e = simple(1).single()
        for (junk in listOf("", "x", "miles-logbook=1", e.content.replace("BUSINESS", "?").replace("OPEN", "?"), e.content.replace("2026", "abc"), "miles-logbook=2\n" + e.content.substringAfter('\n'))) {
            val broken = listOf(e.copy(content = junk))
            assertNull(junk, broken.single().facts)
            assertEquals(1, LogbookReport.of(broken).unreadable.size)
            assertTrue("BESCHÄDIGT" in Logbook.csv(broken, true))
        }
    }

    @Test fun `strange trips do not crash`() {
        val t = trip(1).copy(zoneId = "Mars/Olympus", totals = TripTotals(distanceM = Double.NaN), odometerStartKm = Double.POSITIVE_INFINITY)
        val f = chain(t to monday).single().facts!!
        assertEquals(0.0, f.distanceKm, 0.0)
        assertNull(f.odometerStartKm)
        assertEquals("Z", f.start.offset.id)
    }

    // CSV

    private fun parse(csv: String, separator: Char): List<List<String>> {
        val rows = mutableListOf(mutableListOf(StringBuilder()))
        var quoted = false
        var i = 1   // after the byte order mark
        while (i < csv.length) {
            val c = csv[i]
            when {
                quoted && c == '"' && csv.getOrNull(i + 1) == '"' -> { rows.last().last().append('"'); i++ }
                c == '"' -> quoted = !quoted
                !quoted && c == separator -> rows.last() += StringBuilder()
                !quoted && c == '\r' -> { i++; rows += mutableListOf(StringBuilder()) }
                else -> rows.last().last().append(c)
            }
            i++
        }
        return rows.dropLast(1).map { r -> r.map { it.toString() } }
    }

    private val business = trip(1, km = 1234.56, purpose = TripPurpose.BUSINESS, business = visit.copy(reason = "Angebot; \"groß\"\nzweite Zeile, usw."))

    @Test fun `german table`() {
        val csv = Logbook.csv(chain(business to monday + hour), true)
        assertEquals('\uFEFF', csv[0])
        val (head, row) = parse(csv, ';')
        assertEquals(head.size, row.size)
        val cells = head.zip(row).toMap()
        assertEquals("02.03.2026", cells["Datum Beginn"])
        assertEquals("08:15", cells["Uhrzeit Beginn"])
        assertEquals("1000,0", cells["Kilometerstand Beginn"])
        assertEquals("1234,6", cells["Strecke km"])
        assertEquals("geschäftlich", cells["Art der Fahrt"])
        assertEquals("Müller GmbH, Köln", cells["Reiseziel"])
        assertEquals("Angebot; \"groß\"\nzweite Zeile, usw.", cells["Reisezweck"])
        assertEquals("02.03.2026 09:15", cells["Erfasst am"])
        assertEquals("Golf; \"blau\"", cells["Fahrzeug"])
        assertEquals(64, cells["Prüfsumme"]!!.length)
    }

    @Test fun `english table`() {
        val (head, row) = parse(Logbook.csv(chain(business to monday + hour), false), ',')
        assertEquals(head.size, row.size)
        val cells = head.zip(row).toMap()
        assertEquals("2026-03-02", cells["Start date"])
        assertEquals("1234.6", cells["Distance (km)"])
        assertEquals("business", cells["Type of trip"])
        assertEquals("Müller GmbH, Köln", cells["Destination"])
    }

    @Test fun `changes, gaps and commute appear in the table`() {
        val c = chain(trip(1) to monday + hour, trip(2, odometer = 1031.5, purpose = TripPurpose.COMMUTE) to monday + 2 * day, trip(1, purpose = TripPurpose.BUSINESS, business = visit) to monday + 3 * day)
        val rows = parse(Logbook.csv(c, true), ';').let { t -> t.drop(1).map { t[0].zip(it).toMap() } }
        assertEquals(2, rows.size)
        assertTrue("05.03.2026 08:15 Art: nicht zugeordnet -> geschäftlich" in rows[0]["Änderungen"]!!)
        assertTrue("Reisezweck: leer -> \"Angebot besprechen\"" in rows[0]["Änderungen"]!!)
        assertEquals("11,5", rows[1]["Nicht erfasste km davor"])
        assertEquals("Wohnung - erste Tätigkeitsstätte", rows[1]["Reisezweck"])
    }

    @Test fun `text that a spreadsheet would run stays text`() {
        for (evil in listOf("=1+1", "+49 221 1", "-2+3", "@SUM(A1)", " =HYPERLINK(\"http://x\")", "\t=1", "\n=1", "＝1", "\u200B=1")) {
            val cells = parse(Logbook.csv(chain(trip(1, purpose = TripPurpose.BUSINESS, business = visit.copy(partner = evil)) to monday), true), ';')
            assertTrue(evil, cells[1][cells[0].indexOf("Geschäftspartner")].startsWith("'"))
        }
        val gap = parse(Logbook.csv(chain(trip(1) to monday, trip(2, odometer = 1010.0) to monday + day), true), ';')
        assertEquals("a negative number is no formula", "-10,0", gap[2][gap[0].indexOf("Nicht erfasste km davor")])
        assertEquals("a harmless text stays as it is", "A=B", Csv.harmless("A=B"))
    }

    @Test fun `quotes are doubled, numbers stay numbers`() {
        val csv = Csv(german = true).apply { row(listOf("ein \"Test\"", 1234.56, -2.0, 7, null, "a,b", Double.NaN, "plain")) }
        assertEquals("\uFEFF\"ein \"\"Test\"\"\";1234,6;-2,0;7;;\"a,b\";;plain\r\n", csv.toString())
    }

    @Test fun `the same trip gives the same content, another one does not`() {
        assertEquals(simple(1), simple(1))
        assertNotEquals(simple(1)[0].hash, chain(trip(1, note = "x") to monday + day)[0].hash)
    }
}
