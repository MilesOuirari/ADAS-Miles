package com.adasmiles.contracts

enum class RoadUser { CAR, TRUCK, BUS, MOTORCYCLE, BICYCLE, PERSON }
enum class Sight { GOOD, REDUCED, BLIND }
enum class SightReason { NONE, DARK, GLARE, LOW_CONTRAST, COVERED, SHAKING }
enum class AlertLevel { NONE, INFO, CAUTION, CRITICAL }
enum class AlertKind { NONE, CLOSING_IN, TOO_CLOSE, PERSON_AHEAD, SPEEDING, LANE_DRIFT, LEAD_MOVED, LIMITED_VIEW }

data class Alert(val kind: AlertKind, val level: AlertLevel, val serial: Long, val track: Long) {
    companion object { val None = Alert(AlertKind.NONE, AlertLevel.NONE, 0, 0) }
}

/** Speed limit as shown to the driver. */
sealed interface Limit {
    data object Unknown : Limit
    data object None : Limit
    data class Kmh(val value: Int, val wetOnly: Boolean) : Limit
}

data class SeenRoadUser(
    val id: Long, val kind: RoadUser,
    val ahead: Float, val right: Float, val relativeSpeed: Float,
    val reliable: Boolean, val inPath: Boolean,
    /** Box in the camera picture, each value 0..1. */
    val left: Float, val top: Float, val rightEdge: Float, val bottom: Float,
    /** Direction it faces, clockwise [rad]; 0 = like our own car. null = not known. */
    val heading: Float? = null,
    /** The camera is sure of the direction. Otherwise it is drawn pale and dashed. */
    val headingSure: Boolean = false,
    /** As a box on the road; null = only the flat one above is known. */
    val solid: SolidBox? = null,
)

/** A place in the camera picture, as shares of its width and height. May lie outside of it. */
data class Spot(val x: Float, val y: Float)

/**
 * `corners`: on the road behind left, behind right, front right and front left as the road user faces, then the same four
 * above. `arrow`: two places on the road, from the front on.
 */
data class SolidBox(val corners: List<Spot>, val arrow: List<Spot>)

/** Same order as in the core. */
enum class LightColour { UNKNOWN, RED, RED_YELLOW, YELLOW, GREEN, OFF }

/** A traffic light in the camera picture, each edge 0..1. */
data class SeenLight(
    val left: Float, val top: Float, val right: Float, val bottom: Float, val colour: LightColour,
    /** Meant for our lane, as far as can be seen. */
    val ours: Boolean,
    val sure: Boolean,
)

/** A point of the edge of the road. */
data class EdgeSpot(
    val at: Spot,
    /** 0..1 */
    val sure: Float,
    /** A side road or junction lies between this point and the next one. */
    val open: Boolean,
)

/** One moment of a drive in SI units. null = not known; the display must then stay empty. */
data class Reading(
    val time: Double,
    val demo: Boolean = false,
    val speed: Float? = null,
    val acceleration: Float = 0f,
    val lateral: Float = 0f,
    /** Road gradient, 0.05 = 5 % uphill. */
    val slope: Float? = null,
    val gpsOk: Boolean = false,
    val latitude: Double? = null, val longitude: Double? = null,
    val altitude: Float? = null, val heading: Float? = null, val gpsAccuracy: Float? = null,
    /** 0..1; the camera learns how it is mounted. Distances and warnings need 1. */
    val calibration: Float = 0f,
    val calibrated: Boolean = false,
    val poseHeight: Float = 0f, val posePitch: Float = 0f, val poseYaw: Float = 0f, val poseRoll: Float = 0f,
    /** Own position in the lane, positive = right of the middle. */
    val laneOffset: Float? = null, val laneWidth: Float? = null,
    val limit: Limit = Limit.Unknown,
    val sight: Sight = Sight.GOOD, val sightReason: SightReason = SightReason.NONE,
    val alert: Alert = Alert.None,
    val leadDistance: Float? = null, val leadRelativeSpeed: Float? = null, val leadTimeToContact: Float? = null,
    /** Only then the distance may be shown as a number. */
    val leadReliable: Boolean = false,
    val headway: Float? = null,
    val fps: Float = 0f, val latencyMs: Float = 0f, val tier: Int = 1,
    val roadUsers: List<SeenRoadUser> = emptyList(),
    /** For the camera view only, nearest first. No warning comes from it. */
    val lights: List<SeenLight> = emptyList(),
    /** Edges of the road left and right in the camera picture, from near to far. */
    val leftEdge: List<EdgeSpot> = emptyList(), val rightEdge: List<EdgeSpot> = emptyList(),
)
