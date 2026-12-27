package com.adasmiles.contracts

/** Kotlin side of core/include/miles/packet.hpp. Keep the order identical. */
object LivePacket {
    enum class F {
        VERSION, TIME, DEMO,
        SPEED, SPEED_SIGMA, ACCEL, LATERAL, YAW_RATE, SLOPE, SLOPE_VALID,
        GPS_OK, LAT, LON, ALTITUDE, HEADING, GPS_ACCURACY,
        POSE_PITCH, POSE_YAW, POSE_ROLL, POSE_HEIGHT, POSE_PROGRESS, POSE_VALID,
        LANE_VALID, LANE_OFFSET, LANE_WIDTH, CURVATURE,
        LIMIT, LIMIT_CONFIDENCE, LIMIT_WET,
        SIGHT, SIGHT_REASON,
        ALERT_KIND, ALERT_LEVEL, ALERT_SERIAL, ALERT_TRACK,
        LEAD_ID, LEAD_DISTANCE, LEAD_SPEED, LEAD_TTC, HEADWAY, LEAD_RELIABLE,
        FPS, LATENCY, TIER,
        TRACK_COUNT,
    }

    enum class T { ID, CLASS, X, Y, VX, RELIABLE, IN_PATH, X0, Y0, X1, Y1 }

    const val VERSION = 1
    const val TRACKS = 24
    val HEAD = F.entries.size
    val TRACK = T.entries.size
    val SIZE = HEAD + TRACKS * TRACK

    fun read(p: DoubleArray): Reading? {
        if (p.size < SIZE || p[0] != VERSION.toDouble()) return null
        fun d(f: F): Double? = p[f.ordinal].takeUnless { it.isNaN() }
        fun f(f: F): Float? = d(f)?.toFloat()
        fun on(f: F) = p[f.ordinal] > 0.5
        fun n(f: F) = f(f) ?: 0f
        fun i(f: F) = d(f)?.toInt() ?: 0
        val lead = i(F.LEAD_ID) != 0
        val limit = i(F.LIMIT)
        return Reading(
            time = p[F.TIME.ordinal], demo = on(F.DEMO),
            speed = f(F.SPEED), acceleration = n(F.ACCEL), lateral = n(F.LATERAL),
            slope = if (on(F.SLOPE_VALID)) f(F.SLOPE) else null,
            gpsOk = on(F.GPS_OK), latitude = d(F.LAT), longitude = d(F.LON),
            altitude = f(F.ALTITUDE), heading = f(F.HEADING), gpsAccuracy = f(F.GPS_ACCURACY),
            calibration = n(F.POSE_PROGRESS), calibrated = on(F.POSE_VALID),
            poseHeight = n(F.POSE_HEIGHT), posePitch = n(F.POSE_PITCH), poseYaw = n(F.POSE_YAW), poseRoll = n(F.POSE_ROLL),
            laneOffset = if (on(F.LANE_VALID)) f(F.LANE_OFFSET) else null, laneWidth = f(F.LANE_WIDTH),
            limit = when {
                limit > 0 -> Limit.Kmh(limit, on(F.LIMIT_WET))
                limit < 0 -> Limit.None
                else -> Limit.Unknown
            },
            sight = Sight.entries.getOrElse(i(F.SIGHT)) { Sight.BLIND },
            sightReason = SightReason.entries.getOrElse(i(F.SIGHT_REASON)) { SightReason.NONE },
            alert = Alert(
                AlertKind.entries.getOrElse(i(F.ALERT_KIND)) { AlertKind.NONE },
                AlertLevel.entries.getOrElse(i(F.ALERT_LEVEL)) { AlertLevel.NONE },
                p[F.ALERT_SERIAL.ordinal].toLong(), p[F.ALERT_TRACK.ordinal].toLong(),
            ),
            leadDistance = if (lead) f(F.LEAD_DISTANCE) else null,
            leadRelativeSpeed = if (lead) f(F.LEAD_SPEED) else null,
            leadTimeToContact = if (lead) f(F.LEAD_TTC) else null,
            leadReliable = lead && on(F.LEAD_RELIABLE),
            headway = if (lead) f(F.HEADWAY) else null,
            fps = n(F.FPS), latencyMs = n(F.LATENCY), tier = i(F.TIER),
            roadUsers = List(i(F.TRACK_COUNT).coerceIn(0, TRACKS)) { k ->
                fun t(t: T) = p[HEAD + k * TRACK + t.ordinal].toFloat()
                SeenRoadUser(
                    id = p[HEAD + k * TRACK].toLong(),
                    kind = RoadUser.entries.getOrElse(t(T.CLASS).toInt()) { RoadUser.CAR },
                    ahead = t(T.X), right = t(T.Y), relativeSpeed = t(T.VX),
                    reliable = t(T.RELIABLE) > 0.5f, inPath = t(T.IN_PATH) > 0.5f,
                    left = t(T.X0), top = t(T.Y0), rightEdge = t(T.X1), bottom = t(T.Y1),
                )
            },
        )
    }
}
