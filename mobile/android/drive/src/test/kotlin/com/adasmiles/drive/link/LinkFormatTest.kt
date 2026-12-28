package com.adasmiles.drive.link

import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.SharedMoment
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import java.io.ByteArrayInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.util.zip.CRC32
import kotlin.random.Random
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class LinkFormatTest {
    private val full = SharedMoment(
        demo = true, speed = 33.25f, limit = Limit.Kmh(120, wetOnly = true), speedMarginKmh = 10, miles = true,
        alert = Alert(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, 77, 0), headway = 1.5f, leadReliable = true,
        sight = Sight.REDUCED, sightReason = SightReason.GLARE, calibrated = true,
        problems = setOf(Problem.NO_CAMERA_PERMISSION, Problem.TOO_HOT, Problem.NOTIFICATIONS_OFF), rest = true,
    )

    private fun read(bytes: ByteArray) = LinkFormat.read(ByteArrayInputStream(bytes))
    private fun hex(b: ByteArray) = b.joinToString("") { "%02x".format(it) }
    private fun state(m: SharedMoment) = Message.State(9, 7, 40, 12, m)
    private fun again(m: SharedMoment) = (read(LinkFormat.bytes(state(m))) as Message.State).moment

    /** Same frame as the app's, made by hand. */
    private fun frame(version: Int, type: Int, content: ByteArray): ByteArray {
        val head = ByteBuffer.allocate(6 + content.size).putShort(0x4D4C).put(version.toByte()).put(type.toByte()).putShort(content.size.toShort()).put(content).array()
        return head + ByteBuffer.allocate(4).putInt(CRC32().apply { update(head) }.value.toInt()).array()
    }

    /** Phones with different versions of the app meet. If this test fails, raise LinkFormat.VERSION. */
    @Test fun `version 1 looks like this`() {
        assertEquals(1, LinkFormat.VERSION)
        assertEquals("4d4c0101" + "0011" + "000a" + "41444153204d696c6573" + "0003" + "312e30", hex(LinkFormat.bytes(Message.Hello(1, "ADAS Miles", "1.0"))).dropLast(8))
        assertEquals(
            "4d4c0102" + "0028" + "00000009" + "00000007" + "0028" + "000c" + "3f" + "42050000" + "0078" + "0a" + "03" + "03" + "000000000000004d" + "3fc00000" + "01" + "02" + "00000221",
            hex(LinkFormat.bytes(state(full))).dropLast(8),
        )
        assertEquals("4d4c0103" + "0004" + "0000000a", hex(LinkFormat.bytes(Message.End(10))).dropLast(8))
        assertEquals("4d4c0104" + "0004" + "00000009", hex(LinkFormat.bytes(Message.Answer(9))).dropLast(8))
        assertArrayEquals(frame(1, 4, byteArrayOf(0, 0, 0, 9)), LinkFormat.bytes(Message.Answer(9)))
        assertEquals(listOf("NONE", "CLOSING_IN", "TOO_CLOSE", "PERSON_AHEAD", "SPEEDING", "LANE_DRIFT", "LEAD_MOVED", "LIMITED_VIEW"), AlertKind.entries.map { it.name })
        assertEquals(listOf("NONE", "INFO", "CAUTION", "CRITICAL"), AlertLevel.entries.map { it.name })
        assertEquals(listOf("GOOD", "REDUCED", "BLIND"), Sight.entries.map { it.name })
        assertEquals(listOf("NONE", "DARK", "GLARE", "LOW_CONTRAST", "COVERED", "SHAKING"), SightReason.entries.map { it.name })
        assertEquals(
            listOf("NO_CAMERA_PERMISSION", "NO_LOCATION_PERMISSION", "LOCATION_OFF", "CAMERA_BUSY", "CAMERA_FAILED", "TOO_HOT", "STORAGE_FULL", "NO_GYROSCOPE", "MODEL_FAILED", "NOTIFICATIONS_OFF", "SOUND_OFF", "NETWORKS_MISSING"),
            Problem.entries.map { it.name },
        )
    }

    @Test fun `every value arrives as it was sent`() {
        assertEquals(state(full), read(LinkFormat.bytes(state(full))))
        // One at a time, so that no two are mixed up.
        val none = SharedMoment()
        for (m in listOf(
            none, none.copy(demo = true), none.copy(speed = 0f), none.copy(speed = 12.5f), none.copy(limit = Limit.None), none.copy(limit = Limit.Kmh(5, false)), none.copy(limit = Limit.Kmh(80, true)),
            none.copy(speedMarginKmh = 30), none.copy(miles = true), none.copy(headway = 0.4f), none.copy(leadReliable = true), none.copy(calibrated = true), none.copy(rest = true), none.copy(waiting = true),
        ) + AlertKind.entries.map { none.copy(alert = Alert(it, AlertLevel.CAUTION, Long.MAX_VALUE, 0)) } + AlertLevel.entries.map { none.copy(alert = Alert(AlertKind.TOO_CLOSE, it, 1, 0)) } +
            Sight.entries.map { none.copy(sight = it) } + SightReason.entries.map { none.copy(sightReason = it) } + Problem.entries.map { none.copy(problems = setOf(it)) }) assertEquals(m, again(m))
        assertEquals("the longest name still fits", 60, (read(LinkFormat.bytes(Message.Hello(1, "€".repeat(300), "€".repeat(300)))) as Message.Hello).app.length)
        for (m in listOf(Message.Hello(1, "Größe 😀", ""), Message.End(Int.MAX_VALUE), Message.Answer(0))) assertEquals(m, read(LinkFormat.bytes(m)))
    }

    @Test fun `what is not known or makes no sense stays empty`() {
        for (x in listOf(null, Float.NaN, Float.POSITIVE_INFINITY, -1f)) assertNull("$x", again(SharedMoment(speed = x, headway = x)).run { speed ?: headway })
        assertEquals("a long wait is not cut to a short one", 65_535, (read(LinkFormat.bytes(Message.State(1, 0, 90_000, 1_000_000, full))) as Message.State).ageMs)
    }

    @Test fun `one wrong bit is noticed, wherever it is`() {
        val good = LinkFormat.bytes(state(full))
        for (i in good.indices) for (bit in 0 until 8) {
            val bad = good.copyOf().also { it[i] = (it[i].toInt() xor (1 shl bit)).toByte() }
            // Never as "another version": then the user would be sent to the store for a disturbed signal.
            val e = assertThrows("byte $i, bit $bit", IOException::class.java) { read(bad) }
            assertFalse("byte $i, bit $bit", e is OtherVersion)
        }
    }

    @Test fun `a message that ends early is none`() {
        val good = LinkFormat.bytes(state(full))
        for (n in good.indices) assertThrows(IOException::class.java) { read(good.copyOf(n)) }
    }

    @Test fun `noise never does anything but end the connection`() {
        val random = Random(4)
        repeat(20_000) {
            val noise = random.nextBytes(random.nextInt(120))
            // Half of them begin like a real message.
            if (it % 2 == 0) byteArrayOf(0x4D, 0x4C, 1, random.nextInt(5).toByte(), 0, random.nextInt(60).toByte()).copyInto(noise, 0, 0, minOf(6, noise.size))
            assertThrows(IOException::class.java) { read(noise) }
        }
        val endless = ByteArrayInputStream(byteArrayOf(0x4D, 0x4C, 1, 2, 0xEA.toByte(), 0x60) + ByteArray(70_000))
        assertThrows(IOException::class.java) { LinkFormat.read(endless) }
        assertEquals("does not wait for 60 kB", 70_000, endless.available())
    }

    @Test fun `another version is recognised`() {
        val hello = byteArrayOf(0, 1, 'X'.code.toByte(), 0, 3) + "9.1".toByteArray()
        assertEquals(Message.Hello(2, "X", "9.1"), read(frame(2, 1, hello)))
        assertThrows(OtherVersion::class.java) { read(frame(2, 2, ByteArray(41))) }
        // The same version with a warning that this app does not know.
        val strange = LinkFormat.bytes(state(full)).let { it.copyOfRange(6, it.size - 4) }.also { it[20] = 99 }
        assertThrows(OtherVersion::class.java) { read(frame(1, 2, strange)) }
        assertThrows("too short", OtherVersion::class.java) { read(frame(1, 2, ByteArray(10))) }
    }

    @Test fun `a type for later versions is passed over`() =
        assertEquals(Message.End(3), read(frame(1, 200, ByteArray(17)) + LinkFormat.bytes(Message.End(3))))

    @Test fun `neither position nor trip leave the phone`() {
        val r = Reading(12.0, speed = 20f, limit = Limit.Kmh(50, false), gpsOk = true, leadDistance = 30f)
        val somewhere = DriveState(
            DrivePhase.DRIVING, r.copy(latitude = 48.137154, longitude = 11.576124, altitude = 519f, heading = 1f, gpsAccuracy = 3f, slope = 0.03f, alert = Alert(AlertKind.NONE, AlertLevel.NONE, 0, 4711)),
            finishedTrip = 5, energyNow = 6.0,
        )
        val bytes = LinkFormat.bytes(state(somewhere.shared(Settings(holderPhone = "00:11:22:33:44:55"))))
        assertArrayEquals(LinkFormat.bytes(state(DriveState(DrivePhase.DRIVING, r).shared(Settings()))), bytes)
        assertTrue("the test itself: speed does", !bytes.contentEquals(LinkFormat.bytes(state(DriveState(DrivePhase.DRIVING, r.copy(speed = 21f)).shared(Settings())))))
    }

    @Test fun `what the display needs is taken from the drive`() {
        val r = Reading(
            1.0, speed = 33.25f, limit = Limit.Kmh(120, true), alert = Alert(AlertKind.PERSON_AHEAD, AlertLevel.CRITICAL, 77, 3), headway = 1.5f, leadReliable = true,
            sight = Sight.REDUCED, sightReason = SightReason.GLARE, calibrated = true,
        )
        val d = DriveState(DrivePhase.DEMO, r, problems = full.problems, restAfterS = 7200.0)
        assertEquals(full, d.shared(Settings(speedMarginKmh = 10, miles = true)))
        assertEquals(full.copy(waiting = true), d.copy(waiting = true).shared(Settings(speedMarginKmh = 10, miles = true)))
        assertEquals("before the first reading nothing is known", SharedMoment(speedMarginKmh = 5), DriveState(DrivePhase.STARTING).shared(Settings()))
    }
}
