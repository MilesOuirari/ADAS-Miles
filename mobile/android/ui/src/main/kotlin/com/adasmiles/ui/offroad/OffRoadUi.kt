package com.adasmiles.ui.offroad

import androidx.annotation.StringRes
import androidx.compose.runtime.Immutable
import androidx.compose.ui.graphics.vector.ImageVector
import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.PlaceSource
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.WayBackState
import com.adasmiles.ui.Format
import com.adasmiles.ui.Measure
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.drive.DriveUi
import com.adasmiles.ui.drive.Message
import com.adasmiles.ui.drive.saysSilent
import com.adasmiles.trip.Steady
import com.adasmiles.trip.TiltLimit
import kotlin.math.abs

// Camera only takes away the motion sensors, and without them there is no tilt and no way back: the later switch wins.
internal fun Settings.withOffRoad(on: Boolean) = copy(offRoad = on, cameraOnly = cameraOnly && !on)
/** After the notice: it comes only once. */
internal fun Settings.offRoadAccepted() = withOffRoad(true).copy(offRoadNoticeSeen = true)
internal fun Settings.withCameraOnly(on: Boolean) = copy(cameraOnly = on, offRoad = offRoad && !on)

/** One of the two leans of the car. */
@Immutable
data class TiltUi(
    /** For the drawing, signs as in [OffRoad]; null = not known. */
    val angle: Float? = null,
    /** The same as a whole number that does not flicker. */
    val degrees: Int? = null,
    val limit: Int = 45,
    /** The driver's own limit is reached. */
    val over: Boolean = false,
)

/** The next bend on the way back. */
@Immutable
data class BendUi(val right: Boolean, val distance: Measure)

/** Going back along the recorded way. */
@Immutable
data class WayUi(
    /** There is enough of a way to go back on. */
    val recorded: Boolean = false,
    val length: Measure? = null,
    val goingBack: Boolean = false,
    /** Degrees clockwise from the nose of the car; null = show none. */
    val arrow: Float? = null,
    /** The direction is a guess: the arrow is only an outline. */
    val weak: Boolean = false,
    val left: Measure? = null,
    /** Metres, for the drawing. */
    val leftMetres: Float? = null,
    val bend: BendUi? = null,
    val arrived: Boolean = false,
    /** The own place comes from camera and motion sensors, not from GPS. */
    val estimated: Boolean = false,
)

/** What has to be said about the way. */
enum class WayNote(@param:StringRes val title: Int, @param:StringRes val detail: Int?, val icon: ImageVector) {
    LOST(R.string.way_lost, R.string.way_lost_text, Icons.warning),
    UNSURE(R.string.way_unsure, R.string.way_unsure_text, Icons.compass),
    STARTING(R.string.way_starting, R.string.way_starting_text, Icons.compass),
    EMPTY(R.string.way_none, R.string.way_starting_text, Icons.route),
    COASTING(R.string.way_coasting, R.string.way_estimated, Icons.eyeLimited),
    BESIDE(R.string.way_beside, null, Icons.route),
    NO_PLACE(R.string.trouble_location, R.string.way_no_place, Icons.satellite),
}

/** The one line of text that is due. */
@Immutable
sealed interface Line {
    data class Traffic(val message: Message) : Line
    /** [aside]: how far away the way lies, and on which side. */
    data class Way(val note: WayNote, val aside: Measure? = null, val right: Boolean = false) : Line
}

@Immutable
data class RecorderUi(val mode: RecorderMode = RecorderMode.OFF, val time: String = "") {
    val on get() = mode == RecorderMode.RUNNING || mode == RecorderMode.PAUSED_HOT
}

@Immutable
data class OffRoadUi(
    /** As seen from behind, and from the right. */
    val side: TiltUi = TiltUi(), val nose: TiltUi = TiltUi(),
    val zeroed: Boolean = false, val canZero: Boolean = false,
    /** Zero comes from an earlier drive, and nobody said yet that it still fits. */
    val zeroOld: Boolean = false,
    /** Nobody is warned now, and [line] says something else. */
    val silent: Boolean = false,
    val speed: Int? = null,
    val height: Measure? = null, val climbed: Measure? = null,
    /** Degrees clockwise from north, in steps of five. */
    val heading: Int? = null,
    /** Clock time. */
    val sunset: String? = null,
    /** Minutes until then, only during the last hour of light. */
    val lightLeft: Int? = null,
    val way: WayUi = WayUi(),
    /** How far the own place may be off, in metres; null = nothing worth drawing. */
    val circle: Float? = null,
    val line: Line? = null,
    val recorder: RecorderUi = RecorderUi(),
    /** The camera knows the ground ahead. */
    val sees: Boolean = false,
    /** Ground steeper than this is marked. */
    val steep: Int = 45,
)

/**
 * Turns the state of the off-road mode into what is shown. No Android and no clock of its own: the same input in the
 * same order gives the same picture.
 */
class OffRoadUiMaker {
    private val side = TiltLimit()
    private val nose = TiltLimit()
    private val heading = Steady(5)
    private val height = Steady(1)
    private val climbed = Steady(1)
    private var blindSince: Long? = null

    /** [now]: wall clock in milliseconds. */
    fun make(state: OffRoad?, drive: DriveUi, settings: Settings, format: Format, now: Long): OffRoadUi {
        val o = state ?: OffRoad()
        blindSince = if (o.place == PlaceSource.COASTING) blindSince ?: now else null
        val blind = blindSince?.let { now - it >= WEAK_AFTER_MS } == true
        val way = wayOf(o, blind || o.place == PlaceSource.ROUGH, format)
        val line = lineOf(o, drive.message, format)
        val sunset = o.sunset
        return OffRoadUi(
            side = side.of(o.side, settings.tiltSideLimit), nose = nose.of(o.nose, settings.tiltNoseLimit),
            zeroed = o.zeroed, canZero = o.canZero, zeroOld = o.zeroOld,
            silent = drive.silent && (line as? Line.Traffic)?.message?.let { it is Message.Caution || it.saysSilent } != true,
            speed = o.speed?.takeIf { it.isFinite() && it >= 0 }?.let { format.speedNumber(it.toDouble()) } ?: drive.speed,
            height = height.of(o.altitude)?.let { format.height(it.toDouble()) },
            climbed = climbed.of(o.climbed)?.let { c -> format.height(c.toDouble()).let { if (c > 0) it.copy(number = "+" + it.number) else it } },
            heading = heading.of(o.heading)?.mod(360),
            sunset = sunset?.let { format.clock(it) },
            lightLeft = sunset?.let { ((it - now) / 60_000).toInt() }?.takeIf { it in 0..59 },
            way = way,
            circle = o.placeSigma?.takeIf { it.isFinite() && it > 0 && o.place != PlaceSource.GPS && o.place != PlaceSource.LOST && o.place != PlaceSource.NONE },
            line = line,
            recorder = RecorderUi(o.recorder.mode, format.position(o.recorder.seconds.toDouble())),
            sees = o.sees,
            steep = minOf(settings.tiltSideLimit, settings.tiltNoseLimit),
        )
    }

    private fun TiltLimit.of(x: Float?, limit: Int): TiltUi {
        update(x, limit)
        return TiltUi(x?.takeIf { it.isFinite() }, degrees?.let(::abs), limit, over)
    }

    companion object {
        private const val WEAK_AFTER_MS = 2000L

        private fun wayOf(o: OffRoad, guess: Boolean, format: Format): WayUi {
            val w = o.way
            val back = w.goingBack
            val shown = back && w.state in setOf(WayBackState.ON_WAY, WayBackState.BESIDE) && o.place != PlaceSource.LOST && o.place != PlaceSource.NONE
            val left = w.left?.takeIf { back && it.isFinite() && it >= 0 }
            val bendIn = w.bendIn?.takeIf { shown && w.state == WayBackState.ON_WAY && it.isFinite() && it > 0 }
            val bend = w.bend?.takeIf { it.isFinite() && it != 0f }
            val recorded = w.recorded.takeIf { it.isFinite() && it > 0 }
            return WayUi(
                recorded = w.state != WayBackState.EMPTY,
                length = recorded?.let { format.shortDistance(it.toDouble()) },
                goingBack = back,
                arrow = w.arrow?.takeIf { shown && it.isFinite() },
                weak = guess,
                left = left?.let { format.shortDistance(it.toDouble()) }, leftMetres = left,
                bend = if (bend != null && bendIn != null) BendUi(bend > 0, format.shortDistance(bendIn.toDouble())) else null,
                arrived = back && w.state == WayBackState.ARRIVED,
                estimated = o.place != PlaceSource.GPS && (if (back) left else recorded) != null,
            )
        }

        /**
         * One line at a time. Traffic first. Somebody on the way back then needs to know whether the arrow can be
         * believed; after that comes what is missing, because silence would look like "all clear"; hints come last. That no
         * warning can come is never hidden by the way, see [OffRoadUi.silent].
         */
        private fun lineOf(o: OffRoad, traffic: Message?, format: Format): Line? {
            val other = traffic.takeUnless { it is Message.Critical }
            if (other is Message.Caution) return Line.Traffic(other)
            val note = noteOf(o)
            if (note != null && o.way.goingBack) {
                val aside = o.way.aside?.takeIf { note == WayNote.BESIDE && it.isFinite() }
                return Line.Way(note, aside?.let { format.shortDistance(abs(it).toDouble()) }, (aside ?: 0f) > 0)
            }
            if (other is Message.Rest || other is Message.Waiting || other is Message.Trouble) return Line.Traffic(other)
            return note?.let { Line.Way(it) } ?: other?.let { Line.Traffic(it) }
        }

        private fun noteOf(o: OffRoad): WayNote? {
            val w = o.way
            if (w.goingBack && w.state == WayBackState.ARRIVED) return null
            return when {
                o.place == PlaceSource.LOST -> WayNote.LOST
                o.place == PlaceSource.STARTING && w.arrow == null -> WayNote.STARTING
                w.goingBack && w.state == WayBackState.EMPTY && o.place != PlaceSource.NONE -> WayNote.EMPTY
                // An arrow never just stays away: whoever waits for it is told why.
                w.goingBack && (w.state == WayBackState.UNSURE || o.place == PlaceSource.NONE || w.arrow == null) -> WayNote.UNSURE
                o.place == PlaceSource.COASTING -> WayNote.COASTING
                w.goingBack && w.state == WayBackState.BESIDE -> WayNote.BESIDE
                o.place == PlaceSource.NONE -> WayNote.NO_PLACE
                else -> null
            }
        }
    }
}
