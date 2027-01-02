package com.adasmiles.contracts

import kotlinx.coroutines.flow.Flow

/** Everything the off-road screen shows ten times per second. Null = not known, never a made-up number. Degrees, metres, metres per second. */
data class OffRoad(
    /** Lean of the car to the side, positive = the right wheels are lower. */
    val side: Float? = null,
    /** Lean of the car along, positive = nose up. */
    val nose: Float? = null,
    /** The driver has set zero on level ground since the phone sits like this. */
    val zeroed: Boolean = false,
    /** ... but in an earlier drive, and nobody knows whether the phone was taken out of its holder since. He may say [OffRoadControl.zeroFits]. */
    val zeroOld: Boolean = false,
    /** The car stands still enough for [OffRoadControl.zeroTilt]. */
    val canZero: Boolean = false,
    val place: PlaceSource = PlaceSource.NONE,
    val placeSigma: Float? = null,
    /** Clockwise from north. */
    val heading: Float? = null,
    val speed: Float? = null,
    val altitude: Float? = null,
    /** Height against the start of the way. */
    val climbed: Float? = null,
    /** Milliseconds since 1970. */
    val sunset: Long? = null,
    val way: WayBack = WayBack(),
    val recorder: RecorderState = RecorderState(),
    /** The camera knows the kinds of ground: [OffRoadControl.ground] has something to show. */
    val sees: Boolean = false,
)

enum class PlaceSource {
    NONE, GPS,
    /** GPS, but so far off that it says little about the place here. The way is recorded all the same. */
    ROUGH,
    /** No GPS, and the own speed is not certain yet. */
    STARTING,
    /** No GPS: from camera and motion sensors. */
    ESTIMATED,
    /** No GPS, and the camera sees too little: for seconds only. */
    COASTING, LOST,
}

/** In the order of miles::WayState. */
enum class WayBackState {
    /** Less than 20 m recorded. */
    EMPTY,
    /** Recording; nobody asked for the way back. */
    FORWARD,
    ON_WAY, BESIDE,
    /** Place or direction are too uncertain for an arrow. */
    UNSURE, ARRIVED,
}

data class WayBack(
    val state: WayBackState = WayBackState.EMPTY,
    val goingBack: Boolean = false,
    /** Clockwise from the nose of the car; null = show none. */
    val arrow: Float? = null,
    /** Along the way to its start. */
    val left: Float? = null,
    /** From the car to the way, positive = the way lies to the right. */
    val aside: Float? = null,
    val sigma: Float? = null,
    /** Next bend, clockwise, and the distance to it. */
    val bend: Float? = null, val bendIn: Float? = null,
    /** Length of the recorded way. */
    val recorded: Float = 0f,
)

enum class RecorderMode { OFF, RUNNING, PAUSED_HOT, FULL, FAILED }

data class RecorderState(val mode: RecorderMode = RecorderMode.OFF, val seconds: Int = 0, val bytes: Long = 0)

/** What the driver can do in the off-road mode, and the pictures that are too large for [DriveState]. Calls never block. */
interface OffRoadControl {
    /** "The car stands level now." False while it moves; then nothing changes. */
    fun zeroTilt(): Boolean
    /** The zero of an earlier drive still fits. */
    fun zeroFits()
    /** On: lead back along the recorded way. Off: go on recording. */
    fun goBack(on: Boolean)
    /** Forgets the recorded way and begins a new one here. */
    fun newWay()
    fun record(on: Boolean)
    /** The recorded way for drawing; null = nothing recorded. Any thread, a few times per second. */
    fun way(): WayPicture?
    /** The ground ahead from above; null = the camera does not know it. Any thread, a few times per second. */
    fun ground(): GroundPicture?
    /** What was recorded for later training. Stays on the phone until somebody shares it. */
    val recordings: Flow<List<OffRoadRecording>>
    suspend fun deleteRecording(id: String)
    suspend fun deleteAllRecordings()
    /** Content address of one file with everything in it, or null on error. May take minutes. */
    suspend fun shareRecording(id: String): String?
}

/** The recorded way in its own axes, metres; the start is (0, 0). x and y are turned like "ahead" and "right" on a map without north. */
class WayPicture(
    /** Changes with the points and with [home]. */
    val version: Int,
    /** Direction of north, degrees clockwise from x; null = not known. */
    val north: Float?,
    val carX: Float, val carY: Float,
    /** Degrees clockwise from x; null = nobody knows where its nose points. */
    val carHeading: Float?,
    /** From the start to now. */
    val x: FloatArray, val y: FloatArray,
    /** How far the place may be off. */
    val sigma: FloatArray,
    /** Recorded without GPS. */
    val estimated: BooleanArray,
    /** Nothing was recorded between the point before and this one. */
    val gap: BooleanArray,
    /** Leads back to the start; all false while nobody goes back. Detours do not. */
    val home: BooleanArray = BooleanArray(x.size),
)

/** In the order of miles::GroundKind. */
enum class GroundKind { EASY, SLOW, SOFT, PLANTS, HARD, SKY }

/** Columns from left to right with the car in the middle, rows from near to far, all row by row. */
class GroundPicture(
    val columns: Int, val rows: Int,
    /** Edge of a cell in metres. */
    val cell: Float,
    /** Number of a [GroundKind]; 255 = never seen. */
    val kind: ByteArray,
    /** Slope in degrees; 255 = not known. */
    val steep: ByteArray,
    /** 1 = behind an edge, the camera cannot look there. */
    val hidden: ByteArray,
)

data class OffRoadRecording(val id: String, val timeMillis: Long, val seconds: Int, val bytes: Long)
