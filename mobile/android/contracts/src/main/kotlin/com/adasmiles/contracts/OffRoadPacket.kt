package com.adasmiles.contracts

import kotlin.math.abs

/** Kotlin side of OffRoadField in core/include/miles/offroad.hpp and of core/src/jni/offroad_arrays.hpp. Keep the order identical. */
object OffRoadPacket {
    enum class F {
        VERSION, TIME,
        SIDE, NOSE, TILT_SIGMA, ZEROED,
        SLAM_STATE, PIECE, SPEED, SPEED_SIGMA, SIZE_SIGMA, STANDING, SLIDING, POINTS,
        WAY_STATE, ARROW, ARROW_SIGMA, LEFT, ASIDE, WAY_SIGMA, BEND, BEND_IN, RECORDED, GOING_BACK,
        PLACE_KNOWN, LAT, LON, ALTITUDE, HEADING, PLACE_SIGMA, ESTIMATED,
        CLIMBED,
        PICTURES_PER_SECOND, SLAM_MS, LOST, GROUND_PER_SECOND,
    }

    /** In the order of miles::SlamState. */
    enum class Slam { OFF, STARTING, TRACKING, COASTING, LOST }

    const val VERSION = 2
    val SIZE = F.entries.size
    /** Numbers that are kept between drives. */
    const val KEPT = 15
    /** Numbers of one line of slam.csv. */
    const val SLAM_ROW = 16

    /** Above these nothing is shown: a wrong lean or arrow is worse than none. Radians, as in offroad.hpp and way_back.hpp. */
    private const val TILT_UNSURE = 0.1
    private const val ARROW_UNSURE = 0.44

    /** What the core alone knows at one moment. Null = not known. Degrees, metres, metres per second. */
    class Moment(
        val side: Float?, val nose: Float?, val zeroed: Boolean,
        val slam: Slam, val speed: Float?, val standing: Boolean,
        val way: WayBack,
        val latitude: Double?, val longitude: Double?, val altitude: Float?, val heading: Float?, val placeSigma: Float?,
        val climbed: Float?, val sees: Boolean,
    )

    fun read(p: DoubleArray): Moment? {
        if (p.size < SIZE || p[0] != VERSION.toDouble()) return null
        fun d(f: F): Double? = p[f.ordinal].takeIf { it.isFinite() }
        fun f(f: F): Float? = d(f)?.toFloat()
        fun on(f: F) = p[f.ordinal] > 0.5
        fun degrees(f: F): Float? = d(f)?.let { Math.toDegrees(it).toFloat() }
        fun i(f: F) = d(f)?.toInt() ?: 0
        val level = d(F.TILT_SIGMA)?.let { it <= TILT_UNSURE } ?: false
        val known = on(F.PLACE_KNOWN)
        val state = WayBackState.entries.getOrElse(i(F.WAY_STATE)) { WayBackState.EMPTY }
        val back = state > WayBackState.FORWARD
        val led = state == WayBackState.ON_WAY || state == WayBackState.BESIDE
        val bend = degrees(F.BEND)?.takeIf { led && abs(it) > 1f }
        return Moment(
            side = if (level) degrees(F.SIDE) else null, nose = if (level) degrees(F.NOSE) else null, zeroed = on(F.ZEROED),
            slam = Slam.entries.getOrElse(i(F.SLAM_STATE)) { Slam.OFF },
            speed = f(F.SPEED), standing = on(F.STANDING),
            way = WayBack(
                state, goingBack = on(F.GOING_BACK),
                arrow = if (led && (d(F.ARROW_SIGMA) ?: 9.0) <= ARROW_UNSURE) degrees(F.ARROW) else null,
                left = if (back) f(F.LEFT) else null, aside = if (led) f(F.ASIDE) else null, sigma = if (back) f(F.WAY_SIGMA) else null,
                bend = bend, bendIn = if (bend != null) f(F.BEND_IN) else null,
                recorded = f(F.RECORDED) ?: 0f,
            ),
            latitude = if (known) d(F.LAT) else null, longitude = if (known) d(F.LON) else null, altitude = if (known) f(F.ALTITUDE) else null,
            heading = if (known) degrees(F.HEADING)?.let(::around) else null, placeSigma = if (known) f(F.PLACE_SIGMA) else null,
            climbed = f(F.CLIMBED), sees = (d(F.GROUND_PER_SECOND) ?: 0.0) > 0,
        )
    }

    private const val LINE_HEAD = 7
    private const val LINE_POINT = 4

    /** `before`: the picture whose version the core was told; its points come again if only the car has moved. */
    fun way(v: FloatArray, before: WayPicture?): WayPicture? {
        if (v.size < LINE_HEAD) return null
        val count = v[6].toInt()
        val version = v[0].toInt()
        val north = if (v[1] > 0.5f) around(Math.toDegrees(v[2].toDouble()).toFloat()) else null
        val heading = v[5].takeIf { it.isFinite() }?.let { around(Math.toDegrees(it.toDouble()).toFloat()) }
        if (count < 0) return before?.takeIf { it.version == version }?.run { WayPicture(version, north, v[3], v[4], heading, x, y, sigma, estimated, gap, home) }
        if (v.size < LINE_HEAD + count * LINE_POINT) return null
        fun at(k: Int, field: Int) = v[LINE_HEAD + k * LINE_POINT + field]
        fun flag(bit: Int) = BooleanArray(count) { at(it, 3).toInt() and bit != 0 }
        return WayPicture(
            version, north, v[3], v[4], heading,
            FloatArray(count) { at(it, 0) }, FloatArray(count) { at(it, 1) }, FloatArray(count) { at(it, 2) },
            estimated = flag(1), gap = flag(2), home = flag(4),
        )
    }

    private const val GROUND_HEAD = 4

    fun ground(b: ByteArray): GroundPicture? {
        if (b.size < GROUND_HEAD) return null
        val columns = b[0].toInt() and 255
        val rows = b[1].toInt() and 255
        val n = columns * rows
        if (n == 0 || b.size < GROUND_HEAD + 3 * n) return null
        fun part(k: Int) = b.copyOfRange(GROUND_HEAD + k * n, GROUND_HEAD + (k + 1) * n)
        return GroundPicture(columns, rows, (b[2].toInt() and 255) / 100f, part(0), part(1), part(2))
    }

    /** 0 to 360. */
    private fun around(degrees: Float) = ((degrees % 360) + 360) % 360
}
