package com.adasmiles.contracts

import java.io.File
import org.junit.Assert.*
import org.junit.Test
import kotlin.math.PI

class OffRoadPacketTest {
    private val core = generateSequence(File("").absoluteFile) { it.parentFile }.map { File(it, "core") }.first { File(it, "include/miles").exists() }
    private fun header(name: String) = File(core, name).readText()

    private fun packet(change: DoubleArray.() -> Unit = {}) = DoubleArray(OffRoadPacket.SIZE) { Double.NaN }.also {
        it[0] = OffRoadPacket.VERSION.toDouble()
        for (f in listOf(OffRoadPacket.F.ZEROED, OffRoadPacket.F.SLAM_STATE, OffRoadPacket.F.WAY_STATE, OffRoadPacket.F.PLACE_KNOWN, OffRoadPacket.F.RECORDED, OffRoadPacket.F.GOING_BACK)) it[f.ordinal] = 0.0
        it.change()
    }
    private operator fun DoubleArray.set(f: OffRoadPacket.F, v: Double) { this[f.ordinal] = v }

    /** The C++ headers are the reference: names and order must be the same here. */
    @Test fun sameOrderAsCore() {
        val h = header("include/miles/offroad.hpp")
        val names = Regex("enum OffRoadField : int \\{(.*?)\\}", RegexOption.DOT_MATCHES_ALL).find(h)!!.groupValues[1].split(",").map { it.trim() }.filter { it.isNotEmpty() }
        assertEquals("OR_SIZE", names.last())
        assertEquals(names.dropLast(1), OffRoadPacket.F.entries.map { "OR_" + it.name })
        assertEquals(names.size - 1, OffRoadPacket.SIZE)
        fun number(text: String, name: String) = Regex("$name\\s*=\\s*(\\d+)").find(text)!!.groupValues[1].toInt()
        assertEquals(OffRoadPacket.VERSION, number(h, "kOffRoadVersion"))
        assertEquals(OffRoadPacket.KEPT, number(h, "kOffRoadKept"))
        assertEquals(OffRoadPacket.SLAM_ROW, number(header("src/jni/offroad_arrays.hpp"), "kSlamRow"))
        fun values(file: String, name: String) = Regex("enum class $name : uint8_t \\{(.*?)\\};", RegexOption.DOT_MATCHES_ALL).find(header("include/miles/$file"))!!
            .groupValues[1].lines().joinToString(" ") { it.substringBefore("///") }.split(",").map { it.trim() }.filter { it.isNotEmpty() } - setOf("COUNT", "UNKNOWN = 255")
        assertEquals(values("slam.hpp", "SlamState"), OffRoadPacket.Slam.entries.map { it.name })
        assertEquals(values("way_back.hpp", "WayState"), WayBackState.entries.map { it.name })
        assertEquals(values("terrain.hpp", "GroundKind"), GroundKind.entries.map { it.name })
    }

    @Test fun unknownStaysUnknown() {
        val m = OffRoadPacket.read(packet())!!
        for (v in listOf(m.side, m.nose, m.speed, m.altitude, m.heading, m.placeSigma, m.climbed, m.latitude, m.way.arrow, m.way.left, m.way.aside, m.way.bend, m.way.bendIn, m.way.sigma)) assertNull(v)
        assertFalse(m.sees || m.standing || m.zeroed)
        assertEquals(0f, m.way.recorded)
        assertNull("another version", OffRoadPacket.read(packet { this[0] = 1.0 }))
        assertNull("half a packet", OffRoadPacket.read(DoubleArray(5)))
    }

    @Test fun degreesAndDoubts() {
        fun lean(sigma: Double) = OffRoadPacket.read(packet { this[OffRoadPacket.F.SIDE] = PI / 6; this[OffRoadPacket.F.NOSE] = -PI / 18; this[OffRoadPacket.F.TILT_SIGMA] = sigma })!!
        assertEquals(30f, lean(0.02).side!!, 1e-3f)
        assertEquals(-10f, lean(0.02).nose!!, 1e-3f)
        assertNull("too uncertain to be shown", lean(0.2).side)
        assertNull(lean(Double.POSITIVE_INFINITY).nose)
        val p = OffRoadPacket.read(packet { this[OffRoadPacket.F.HEADING] = -PI / 2; this[OffRoadPacket.F.LAT] = 48.0 })!!
        assertNull("the place is not known", p.heading); assertNull(p.latitude)
        val q = OffRoadPacket.read(packet { this[OffRoadPacket.F.HEADING] = -PI / 2; this[OffRoadPacket.F.LAT] = 48.0; this[OffRoadPacket.F.PLACE_KNOWN] = 1.0 })!!
        assertEquals(270f, q.heading!!, 1e-3f); assertEquals(48.0, q.latitude!!, 0.0)
    }

    private fun way(state: WayBackState, sigma: Double = 0.1, bend: Double = PI / 2) = OffRoadPacket.read(packet {
        this[OffRoadPacket.F.WAY_STATE] = state.ordinal.toDouble()
        this[OffRoadPacket.F.ARROW] = -PI / 4; this[OffRoadPacket.F.ARROW_SIGMA] = sigma; this[OffRoadPacket.F.LEFT] = 1200.0; this[OffRoadPacket.F.ASIDE] = 3.0
        this[OffRoadPacket.F.WAY_SIGMA] = 4.0; this[OffRoadPacket.F.BEND] = bend; this[OffRoadPacket.F.BEND_IN] = 80.0; this[OffRoadPacket.F.RECORDED] = 2000.0
    })!!.way

    @Test fun anArrowOnlyWhereItHelps() {
        val on = way(WayBackState.ON_WAY)
        assertEquals(-45f, on.arrow!!, 1e-3f); assertEquals(1200f, on.left); assertEquals(3f, on.aside); assertEquals(90f, on.bend!!, 1e-3f); assertEquals(80f, on.bendIn)
        assertNull("no bend ahead", way(WayBackState.ON_WAY, bend = 0.0).bendIn)
        assertNull("direction unsure", way(WayBackState.BESIDE, sigma = 0.6).arrow)
        for (s in listOf(WayBackState.EMPTY, WayBackState.FORWARD, WayBackState.UNSURE, WayBackState.ARRIVED)) assertNull("$s", way(s).arrow)
        assertNull("nobody asked for the way back", way(WayBackState.FORWARD).left)
        assertEquals(1200f, way(WayBackState.UNSURE).left)
        assertEquals(2000f, way(WayBackState.FORWARD).recorded)
        assertFalse(way(WayBackState.EMPTY).goingBack)
        assertTrue("asked for before there is a way, or by the drive before", OffRoadPacket.read(packet { this[OffRoadPacket.F.GOING_BACK] = 1.0 })!!.way.goingBack)
    }

    @Test fun wayAndGround() {
        val line = floatArrayOf(7f, 1f, (PI / 2).toFloat(), 3f, -4f, -(PI / 2).toFloat(), 2f, 0f, 1f, 0.5f, 1f, 2f, 3f, 0.6f, 2f)
        val w = OffRoadPacket.way(line, null)!!
        assertEquals(90f, w.north!!, 1e-3f); assertEquals(270f, w.carHeading!!, 1e-3f)
        assertArrayEquals(floatArrayOf(0f, 2f), w.x, 0f); assertArrayEquals(floatArrayOf(1f, 3f), w.y, 0f)
        assertEquals(listOf(true, false), w.estimated.toList()); assertEquals(listOf(false, true), w.gap.toList())
        assertEquals("nobody goes back", listOf(false, false), w.home.toList())
        val back = OffRoadPacket.way(line.copyOf().also { it[10] = 5f }, null)!!
        assertEquals(listOf(true, false), back.home.toList()); assertEquals(listOf(true, false), back.estimated.toList())
        assertSame("stays with the points", back.home, OffRoadPacket.way(floatArrayOf(7f, 0f, 0f, 5f, 6f, 0f, -1f), back)!!.home)
        val moved = floatArrayOf(7f, 0f, 0f, 5f, 6f, 0f, -1f)
        val m = OffRoadPacket.way(moved, w)!!
        assertSame("points are not sent again", w.x, m.x); assertEquals(5f, m.carX); assertNull(m.north)
        assertNull("nobody knows the direction", OffRoadPacket.way(floatArrayOf(7f, 0f, 0f, 5f, 6f, Float.NaN, -1f), w)!!.carHeading)
        assertNull("points of another version", OffRoadPacket.way(floatArrayOf(8f, 0f, 0f, 5f, 6f, 0f, -1f), w))
        assertNull(OffRoadPacket.way(moved, null))
        assertNull("cut off", OffRoadPacket.way(line.copyOf(10), null))
        val g = OffRoadPacket.ground(byteArrayOf(2, 1, 50, 0, 3, -1, 12, -1, 0, 1))!!
        assertEquals(0.5f, g.cell); assertEquals(2, g.columns); assertEquals(1, g.rows)
        assertArrayEquals(byteArrayOf(3, -1), g.kind); assertArrayEquals(byteArrayOf(12, -1), g.steep); assertArrayEquals(byteArrayOf(0, 1), g.hidden)
        assertNull(OffRoadPacket.ground(byteArrayOf(2, 2, 50, 0, 3)))
        assertNull(OffRoadPacket.ground(ByteArray(0)))
    }
}
