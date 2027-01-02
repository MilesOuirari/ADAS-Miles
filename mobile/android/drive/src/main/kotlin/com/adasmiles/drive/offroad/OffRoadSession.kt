package com.adasmiles.drive.offroad

import android.util.Log
import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.WayPicture
import com.adasmiles.drive.PhoneMemory
import com.adasmiles.drive.camera.Frame
import com.adasmiles.drive.sensors.Fix
import com.adasmiles.drive.sensors.MountTurn
import com.adasmiles.drive.sensors.RawTap
import com.adasmiles.engine.OffRoadCore
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.util.concurrent.atomic.AtomicBoolean

/** What the off-road mode of a drive works with. */
internal class OffRoadParts(
    val core: OffRoadCore, val recorder: OffRoadRecorder, val way: WayFile, val memory: PhoneMemory,
    /** What a recording tells about app and phone. */
    val about: () -> RecordingInfo,
    val nanos: () -> Long, val millis: () -> Long,
)

/**
 * The off-road mode of one drive: way file, recorder, kept values and everything the screen shows. It exists in every drive and
 * does nothing until the driver switches the mode on. Samples come on the sensor thread, pictures on the vision thread,
 * [moment], [tick] and [second] on that of the drive; the rest from anywhere.
 */
internal class OffRoadSession(
    private val parts: OffRoadParts,
    private val carId: Long,
    private val turn: MountTurn,
    private val scope: CoroutineScope,
    /** This drive goes on after the app went down in the middle of it. */
    private val goesOn: Boolean = false,
    /** Fast sensors and more pictures, or as always. */
    private val feed: (Boolean) -> Unit,
) : RawTap {
    private val core = parts.core
    private val recorder = parts.recorder
    private val mix = OffRoadMix()
    /** Opening and closing take seconds and never overlap. */
    private val steps = Mutex()
    private var ground = ""
    /** The file holds the way of this drive. */
    private var began = goesOn
    /** The phone sits differently, and what is stored has not been forgotten yet. */
    private val stale = AtomicBoolean()
    /** The zero comes from an earlier drive, and the driver has not looked at it yet. */
    @Volatile private var oldZero = false
    private var lastSave = 0.0

    /** The driver wants the mode; [on]: it works. Both differ only if the core refuses. */
    @Volatile var wanted = false; private set
    @Volatile private var on = false
    @Volatile private var line: WayPicture? = null

    /** May take seconds. `ground`: the network that knows the kinds of ground, empty = there is none. */
    suspend fun use(want: Boolean, ground: String, keepPlaces: Boolean) = steps.withLock {
        wanted = want
        if (want == on) return@withLock
        if (want) {
            this.ground = ground
            on = begin(keepPlaces)
            if (on) feed(true) else Log.e("miles", "off-road: the core refuses")
        } else end(keepWay = true)
    }

    private suspend fun begin(keepPlaces: Boolean): Boolean {
        val file = parts.way.open(keepPlaces, began)
        forgetZero()
        val kept = parts.memory.offRoad(carId, turn.degrees)
        if (!began) oldZero = kept != null
        if (!core.start(file, began, ground, kept, THREADS)) return false
        began = true
        // Turned while the core was loading: it has got what fits no more.
        return !forgetZero() || core.start(file, true, ground, null, THREADS)
    }

    /** Under [steps], so that nothing that runs beside it writes the old one again. True if there was a reason. */
    private suspend fun forgetZero() = stale.getAndSet(false).also { if (it) parts.memory.forgetOffRoad(carId) }

    private suspend fun end(keepWay: Boolean) {
        if (!on) return
        feed(false)
        recorder.stop()
        keep()
        on = false
        // Also whether he was going back: the core keeps that with the way.
        core.stop(keepWay)
        line = null
    }

    private suspend fun keep() { if (!stale.get()) core.kept()?.let { parts.memory.keepOffRoad(carId, turn.degrees, it) } }

    /** The drive is over. Without the driver's leave nothing stays that tells where he was. */
    suspend fun close(keepPlaces: Boolean) = steps.withLock {
        end(keepPlaces)
        wanted = false
        recorder.close()
        parts.way.close(keepPlaces)
    }

    /** The phone sits in another direction now; the engine was told. Its old zero is wrong in every direction, also if the mode is off now. */
    fun turned() {
        stale.set(true)
        scope.launch(Dispatchers.IO) { steps.withLock { forgetZero() } }
    }

    // What the phone delivers

    override fun accel(nanos: Long, x: Float, y: Float, z: Float) { core.accel(nanos, x, y, z); recorder.accel(nanos, x, y, z) }
    override fun gyro(nanos: Long, x: Float, y: Float, z: Float) { core.gyro(nanos, x, y, z); recorder.gyro(nanos, x, y, z) }
    /** The engine has it already, as all drives do. */
    override fun pressure(nanos: Long, hpa: Float) { recorder.pressure(nanos, hpa) }
    fun gps(f: Fix) { if (on) recorder.gps(f.nanos, f.lat, f.lon, f.altitude, f.speed, f.heading, f.accuracy, f.speedAccuracy) }
    fun picture(frame: Frame) { if (on) recorder.picture(frame) }

    // The drive

    /** 20 times per second. */
    fun tick() { if (on && recorder.state.mode == RecorderMode.RUNNING) core.slamRow(parts.nanos())?.let(recorder::slam) }

    /** `hot`: the phone has to save work. */
    fun second(now: Double, hot: Boolean) {
        if (!on) return
        recorder.pause(hot)
        if (lastSave == 0.0) lastSave = now
        if (now - lastSave < SAVE_S) return
        lastSave = now
        scope.launch(Dispatchers.IO) { steps.withLock { if (on) keep() } }
    }

    /** Null while the driver does not want the mode. */
    fun moment(now: Double, r: Reading?, fix: Fix?, shaking: Float?): OffRoad? =
        if (!wanted) null else mix.mix(now, parts.millis(), if (on) core.at(parts.nanos()) else null, r, fix, shaking, oldZero, recorder.state)

    // The driver

    fun zeroTilt(): Boolean {
        if (!on || !core.zeroTilt(parts.nanos())) return false
        oldZero = false
        // At once: a crash must not cost him the way back to level ground.
        scope.launch(Dispatchers.IO) { steps.withLock { if (on) keep() } }
        return true
    }

    fun zeroFits() { oldZero = false }

    /** Not on the thread of the screen: the core may be busy. [moment] tells when it has happened. */
    fun goBack(back: Boolean) { scope.launch(Dispatchers.IO) { steps.withLock { if (on) core.goBack(back) } } }

    /** The old one is forgotten and a new one begins here. Everything else goes on. */
    fun newWay() {
        scope.launch(Dispatchers.IO) {
            steps.withLock {
                if (!on) { parts.way.forget(); return@withLock }
                core.newWay()
                line = null
            }
        }
    }

    fun record(yes: Boolean) { if (on && yes) recorder.start(parts.about()) else if (!yes) recorder.stop() }
    fun way(): WayPicture? = if (on) core.way(line).also { line = it } else null
    fun ground(): GroundPicture? = if (on) core.ground(parts.nanos()) else null

    private companion object {
        /** For the network of the ground: it has all the time, the others have not. */
        const val THREADS = 2
        /** What was learned changes slowly. */
        const val SAVE_S = 60.0
    }
}
