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
        assertEquals(names("TrackField", "TF_") - "SIZE", LivePacket.T.entries.map { it.name })
        assertTrue(h.contains("kPacketVersion = ${LivePacket.VERSION};") && h.contains("kPacketTracks  = ${LivePacket.TRACKS};"))
        val types = File(File(h.let { generateSequence(File("").absoluteFile) { f -> f.parentFile }
            .map { f -> File(f, "core/include/miles") }.first { f -> f.exists() } }.path), "types.hpp").readText()
        fun values(name: String) = Regex("enum class $name : uint8_t \\{(.*?)\\}", RegexOption.DOT_MATCHES_ALL).find(types)!!
            .groupValues[1].split(",").map { it.trim() }.filter { it.isNotEmpty() } - "COUNT"
        assertEquals(values("AlertKind"), AlertKind.entries.map { it.name })
        assertEquals(values("AlertLevel"), AlertLevel.entries.map { it.name })
        assertEquals(values("Sight"), Sight.entries.map { it.name })
        assertEquals(values("SightReason"), SightReason.entries.map { it.name })
        assertEquals(values("ObjClass"), RoadUser.entries.map { it.name })
    }

    @Test fun unknownStaysUnknown() {
        val p = DoubleArray(LivePacket.SIZE)
        p[0] = 1.0
        p[LivePacket.F.SPEED.ordinal] = Double.NaN
        p[LivePacket.F.LEAD_DISTANCE.ordinal] = 12.0        // without a lead id
        val r = LivePacket.read(p)!!
        assertNull(r.speed); assertNull(r.leadDistance); assertNull(r.slope); assertNull(r.laneOffset)
        assertEquals(Limit.Unknown, r.limit)
        p[0] = 2.0
        assertNull(LivePacket.read(p))
    }
}
