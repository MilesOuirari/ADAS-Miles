package com.adasmiles.contracts

import java.io.File
import org.junit.Assert.*
import org.junit.Test

class LivePacketTest {
    /** The C++ header is the reference: names and order must be the same here. */
    @Test fun sameOrderAsCore() {
        val h = generateSequence(File("").absoluteFile) { it.parentFile }
            .map { File(it, "core/include/miles/packet.hpp") }.first { it.exists() }.readText()
        fun names(enum: String, prefix: String) =
            Regex("enum $enum : int \\{(.*?)\\}", RegexOption.DOT_MATCHES_ALL).find(h)!!.groupValues[1]
                .split(",").map { it.trim() }.filter { it.startsWith(prefix) }.map { it.removePrefix(prefix) }
        assertEquals(names("PacketField", "PK_") - "HEAD_SIZE", LivePacket.F.entries.map { it.name })
        assertEquals(names("TrackField", "TF_").map { it.substringBefore(" ") } - "SIZE", LivePacket.T.entries.map { it.name })
        assertEquals(names("LightField", "LF_") - "SIZE", LivePacket.L.entries.map { it.name })
        assertEquals(names("EdgeField", "EF_") - "SIZE", LivePacket.E.entries.map { it.name })
        assertTrue(h.contains("TF_ARROW = TF_CORNERS + 16,") && h.contains("TF_SIZE  = TF_ARROW + 4"))
        fun number(name: String) = Regex("$name +=\\s*(\\d+);").find(h)!!.groupValues[1].toInt()
        assertEquals(LivePacket.VERSION, number("kPacketVersion"))
        assertEquals(LivePacket.TRACKS, number("kPacketTracks"))
        assertEquals(LivePacket.LIGHTS, number("kPacketLights"))
        assertEquals(LivePacket.EDGE, number("kPacketEdge"))
        assertEquals(LivePacket.HEAD + 24 * 33 + 8 * 7 + 2 * 24 * 4, LivePacket.SIZE)
        val folder = generateSequence(File("").absoluteFile) { it.parentFile }.map { File(it, "core/include/miles") }.first { it.exists() }
        val types = File(folder, "types.hpp").readText() + File(folder, "surroundings.hpp").readText()
        fun values(name: String) = Regex("enum class $name : uint8_t \\{(.*?)\\}", RegexOption.DOT_MATCHES_ALL).find(types)!!
            .groupValues[1].split(",").map { it.trim() }.filter { it.isNotEmpty() } - "COUNT"
        assertEquals(values("AlertKind"), AlertKind.entries.map { it.name })
        assertEquals(values("AlertLevel"), AlertLevel.entries.map { it.name })
        assertEquals(values("Sight"), Sight.entries.map { it.name })
        assertEquals(values("SightReason"), SightReason.entries.map { it.name })
        assertEquals(values("ObjClass"), RoadUser.entries.map { it.name })
        assertEquals(values("LightColour"), LightColour.entries.map { it.name })
    }

    @Test fun unknownStaysUnknown() {
        val p = DoubleArray(LivePacket.SIZE)
        p[0] = LivePacket.VERSION.toDouble()
        p[LivePacket.F.SPEED.ordinal] = Double.NaN
        p[LivePacket.F.LEAD_DISTANCE.ordinal] = 12.0        // without a lead id
        val r = LivePacket.read(p)!!
        assertNull(r.speed); assertNull(r.leadDistance); assertNull(r.slope); assertNull(r.laneOffset)
        assertEquals(Limit.Unknown, r.limit)
        p[0] = 1.0
        assertNull(LivePacket.read(p))
    }

    @Test fun whatTheCameraViewDraws() {
        val p = DoubleArray(LivePacket.SIZE)
        p[0] = LivePacket.VERSION.toDouble()
        p[LivePacket.F.TRACK_COUNT.ordinal] = 2.0
        p[LivePacket.F.LIGHT_COUNT.ordinal] = 99.0
        p[LivePacket.F.RIGHT_COUNT.ordinal] = 3.0
        val second = LivePacket.HEAD + LivePacket.TRACK
        for (k in 0 until 20) p[LivePacket.HEAD + LivePacket.T.CORNERS.ordinal + k] = k / 20.0
        p[LivePacket.HEAD + LivePacket.T.SURE.ordinal] = 1.0
        p[second + LivePacket.T.HEADING.ordinal] = Double.NaN
        p[second + LivePacket.T.CORNERS.ordinal + 7] = Double.NaN
        val lights = second + (LivePacket.TRACKS - 1) * LivePacket.TRACK
        p[lights + LivePacket.L.entries.size + LivePacket.L.COLOUR.ordinal] = 4.0
        p[lights + LivePacket.L.entries.size + LivePacket.L.OURS.ordinal] = 1.0
        p[LivePacket.SIZE - LivePacket.EDGE * 4 + 2 * 4 + LivePacket.E.OPEN.ordinal] = 1.0
        val r = LivePacket.read(p)!!
        val (a, b) = r.roadUsers
        assertEquals(8, a.solid!!.corners.size)
        assertEquals(Spot(0.8f, 0.85f), a.solid.arrow[0])
        assertTrue(a.headingSure && a.heading == 0f)
        assertNull("half a box is none", b.solid)
        assertNull(b.heading)
        assertEquals(LivePacket.LIGHTS, r.lights.size)
        assertEquals(listOf(LightColour.UNKNOWN to false, LightColour.GREEN to true), r.lights.take(2).map { it.colour to it.ours })
        assertEquals(listOf(false, false, true), r.rightEdge.map { it.open })
        assertTrue(r.leftEdge.isEmpty())
    }
}
