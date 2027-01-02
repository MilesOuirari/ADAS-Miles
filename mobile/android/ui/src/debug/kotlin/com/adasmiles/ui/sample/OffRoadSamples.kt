package com.adasmiles.ui.sample

import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.GroundKind
import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.OffRoadControl
import com.adasmiles.contracts.OffRoadRecording
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.WayBack
import com.adasmiles.contracts.WayBackState
import com.adasmiles.contracts.WayPicture
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.update

/** An invented drive over a quarry track on a July afternoon. */
object OffRoadSamples {
    val settings = Samples.settings.copy(offRoad = true)

    /** Everything known, on the way out. */
    val forward = OffRoad(
        side = 11.4f, nose = 6.2f, zeroed = true, place = PlaceSource.GPS, placeSigma = 4f, heading = 47f, speed = 9 / 3.6f, altitude = 312f, climbed = 46f,
        sunset = Samples.NOW + 3 * 3_600_000, way = WayBack(WayBackState.FORWARD, recorded = 640f),
    )
    /** Going back without GPS, the next bend in sight. */
    val back = forward.copy(
        side = -7.1f, nose = -12.3f, place = PlaceSource.ESTIMATED, placeSigma = 6f, heading = 231f, sunset = Samples.NOW + 40 * 60_000,
        way = WayBack(WayBackState.ON_WAY, goingBack = true, arrow = 24f, left = 412f, aside = 0.4f, sigma = 6f, bend = -48f, bendIn = 82f, recorded = 640f),
    )
    /** A road user list would only distract from what the test is about. */
    private val calm = Samples.following.copy(speed = 9 / 3.6f, limit = Limit.Unknown, leadDistance = null, leadReliable = false, headway = null, roadUsers = emptyList())
    fun drive(offRoad: OffRoad?, standing: Boolean = false): DriveState {
        val speed = if (standing) 0f else calm.speed
        return Samples.driving.copy(reading = calm.copy(speed = speed), offRoad = offRoad?.let { if (standing) it.copy(speed = 0f, canZero = true) else it })
    }

    val recordings = listOf(
        OffRoadRecording("b", Samples.millis(2026, 12, 6, 14, 22), 2112, 2_350_000_000),
        OffRoadRecording("a", Samples.millis(2026, 11, 21, 15, 48), 305, 338_000_000),
    )

    /** The same with a dead end on the way out, which does not lead home. */
    fun detour(): WayPicture = way(412f).run {
        val from = 75
        val out = (1..14).map { Triple(x[from] - 2.6f * it, y[from] + 3f * it, false) }
        val all = (0..from).map { Triple(x[it], y[it], true) } + out + out.reversed() + (from + 1 until x.size).map { Triple(x[it], y[it], true) }
        WayPicture(2, north, carX, carY, carHeading, all.map { it.first }.toFloatArray(), all.map { it.second }.toFloatArray(), FloatArray(all.size), BooleanArray(all.size), BooleanArray(all.size), all.map { it.third }.toBooleanArray())
    }

    /** Nobody knows where the nose points: after a break in the middle of nowhere. */
    fun withoutDirection(): WayPicture = way().run { WayPicture(3, north, carX, carY, null, x, y, sigma, estimated, gap) }

    /** A winding track; [left]: where the car is on it, metres of way from the start, null = at its end. */
    fun way(left: Float? = null, aside: Float = 0f, guessedFrom: Int = 70, gapAt: Int = -1): WayPicture {
        val n = 161
        val x = FloatArray(n)
        val y = FloatArray(n)
        for (i in 1 until n) {
            val s = i * 4f
            val a = 0.5f * sin(s / 62f) + 0.9f * sin(s / 171f + 0.4f) + if (s > 300) (s - 300) / 260f else 0f
            x[i] = x[i - 1] + 4 * cos(a)
            y[i] = y[i - 1] + 4 * sin(a)
        }
        val at = if (left == null) n - 1 else (left / 4).toInt().coerceIn(1, n - 1)
        // Nose along the way, or against it on the way back.
        val d = if (left == null) 1 else -1
        val heading = Math.toDegrees(atan2(d * (y[at] - y[at - 1]), d * (x[at] - x[at - 1])).toDouble()).toFloat()
        val h = Math.toRadians(heading.toDouble())
        return WayPicture(1, 20f, x[at] - aside * sin(h).toFloat(), y[at] + aside * cos(h).toFloat(), heading, x, y, FloatArray(n) { it * 0.1f }, BooleanArray(n) { it > guessedFrom && it < guessedFrom + 45 }, BooleanArray(n) { it == gapAt })
    }

    /** A track through bushes: mud in front, a boulder on the left, and a brow that hides what comes behind it. */
    val ground: GroundPicture by lazy {
        val columns = 40
        val rows = 50
        val kind = ByteArray(columns * rows) { -1 }
        val steep = ByteArray(columns * rows) { -1 }
        val hidden = ByteArray(columns * rows)
        for (r in 0 until rows) for (c in 0 until columns) {
            val i = r * columns + c
            val middle = 19.5f + 4f * sin(r / 15f)
            val off = c - middle
            // The camera sees only what lies in its angle.
            if (kotlin.math.abs(c - 19.5f) > 6 + r * 0.9f) continue
            val brow = r > 38 + 2 * sin(c / 5f) && c < 27
            kind[i] = when {
                brow -> -1
                hypot(off + 11f, r - 24f) < 4 -> GroundKind.HARD.ordinal
                hypot(off * 0.8f - 1, (r - 17f) * 1.2f) < 5 -> GroundKind.SOFT.ordinal
                off in -6f..6f -> GroundKind.EASY.ordinal
                off in -9f..9f -> GroundKind.SLOW.ordinal
                else -> GroundKind.PLANTS.ordinal
            }.toByte()
            if (brow) hidden[i] = 1
            steep[i] = if (off > 9 && r in 26..36) 34 else 6
        }
        GroundPicture(columns, rows, 0.25f, kind, steep, hidden)
    }
}

/** Remembers what was asked of it. */
class FakeOffRoad(start: List<OffRoadRecording> = emptyList(), var way: WayPicture? = OffRoadSamples.way(), var ground: GroundPicture? = null) : OffRoadControl {
    val calls = mutableListOf<String>()
    /** False: the car moves. */
    var level = true
    override val recordings = MutableStateFlow(start)
    override fun zeroTilt(): Boolean { calls += "zero"; return level }
    override fun zeroFits() { calls += "zero fits" }
    override fun goBack(on: Boolean) { calls += "back $on" }
    override fun newWay() { calls += "new way"; way = null }
    override fun record(on: Boolean) { calls += "record $on" }
    override fun way() = way
    override fun ground() = ground
    override suspend fun deleteRecording(id: String) { calls += "delete $id"; recordings.update { l -> l.filter { it.id != id } } }
    override suspend fun deleteAllRecordings() { calls += "delete all"; recordings.value = emptyList() }
    /** False: no room for the copy. */
    var room = true
    /** What a slow disk waits for. */
    var packed: suspend () -> Unit = {}
    override suspend fun shareRecording(id: String): String? { calls += "share $id"; packed(); return "content://offroad/$id".takeIf { room } }
}
