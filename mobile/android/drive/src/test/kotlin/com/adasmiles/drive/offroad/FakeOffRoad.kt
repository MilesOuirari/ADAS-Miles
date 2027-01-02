package com.adasmiles.drive.offroad

import com.adasmiles.contracts.GroundPicture
import com.adasmiles.contracts.OffRoadPacket
import com.adasmiles.contracts.OffRoadRecording
import com.adasmiles.contracts.RecorderMode
import com.adasmiles.contracts.RecorderState
import com.adasmiles.contracts.WayBack
import com.adasmiles.contracts.WayPicture
import com.adasmiles.drive.camera.Frame
import com.adasmiles.engine.OffRoadCore
import kotlinx.coroutines.flow.MutableStateFlow
import java.io.File
import java.util.concurrent.CopyOnWriteArrayList

internal fun coreSays(
    side: Float? = 5f, nose: Float? = -3f, zeroed: Boolean = false, slam: OffRoadPacket.Slam = OffRoadPacket.Slam.TRACKING, speed: Float? = 2f,
    standing: Boolean = false, way: WayBack = WayBack(), latitude: Double? = null, longitude: Double? = null, altitude: Float? = null, heading: Float? = null,
    placeSigma: Float? = null, climbed: Float? = null, sees: Boolean = false,
) = OffRoadPacket.Moment(side, nose, zeroed, slam, speed, standing, way, latitude, longitude, altitude, heading, placeSigma, climbed, sees)

/** Writes the way file like the real core, and notes in `calls` what it is asked. */
internal class FakeOffRoad(private val calls: MutableList<String>) : OffRoadCore {
    @Volatile var opens = true
    @Volatile var level = true
    @Volatile var now: OffRoadPacket.Moment? = null
    @Volatile var line: WayPicture? = null
    /** As the core gives it: nobody has measured yet how high the lens sits. */
    @Volatile var learned = FloatArray(OffRoadPacket.KEPT) { if (it == 10) Float.POSITIVE_INFINITY else it + 0.5f }
    /** What the last start got. */
    @Volatile var given: FloatArray? = null
    @Volatile var on = false
    /** Like the real one it keeps this with the way. */
    @Volatile var back = false
    @Volatile var sameDrive: Boolean? = null
    /** Called in the middle of [start], which takes seconds on a phone. */
    @Volatile var loading: () -> Unit = {}
    private var file: File? = null
    val accels = CopyOnWriteArrayList<Long>()
    val gyros = CopyOnWriteArrayList<Long>()

    override fun start(wayFile: String, sameDrive: Boolean, ground: String, kept: FloatArray?, threads: Int): Boolean {
        calls += "offRoad:$ground"
        given = kept
        this.sameDrive = sameDrive
        loading()
        if (!opens) return false
        back = File(wayFile).let { it.exists() && it.readText().endsWith(BACK) }
        file = File(wayFile).apply { appendText("way ") }
        on = true
        return true
    }
    override fun stop(keepWay: Boolean) {
        calls += "offRoadEnds:$keepWay"
        on = false
        if (!keepWay) file?.delete() else if (back) file?.appendText(BACK)
    }
    override fun accel(nanos: Long, x: Float, y: Float, z: Float) { accels += nanos }
    override fun gyro(nanos: Long, x: Float, y: Float, z: Float) { gyros += nanos }
    override fun at(nanos: Long): OffRoadPacket.Moment? {
        val n = (now ?: coreSays(side = null, nose = null, slam = OffRoadPacket.Slam.OFF, speed = null).takeIf { back } ?: return null).takeIf { on } ?: return null
        return OffRoadPacket.Moment(n.side, n.nose, n.zeroed, n.slam, n.speed, n.standing, n.way.copy(goingBack = back), n.latitude, n.longitude, n.altitude, n.heading, n.placeSigma, n.climbed, n.sees)
    }
    override fun slamRow(nanos: Long) = DoubleArray(OffRoadPacket.SLAM_ROW) { nanos * 1e-9 }.takeIf { on }
    override fun way(before: WayPicture?) = line.takeIf { on }
    override fun ground(nanos: Long): GroundPicture? = null
    override fun zeroTilt(nanos: Long) = on && level
    override fun goBack(on: Boolean) { calls += "goBack:$on"; back = on }
    override fun newWay() { calls += "newWay"; back = false; file?.writeText("new ") }
    override fun kept() = learned.takeIf { on }

    private companion object { const val BACK = "back " }
}

/** Counts what it gets. */
internal class FakeRecorder : OffRoadRecorder {
    @Volatile override var state = RecorderState()
    @Volatile var about: RecordingInfo? = null
    @Volatile var hot = false
    @Volatile var pictures = 0
    @Volatile var fixes = 0
    @Volatile var closed = false
    val accels = CopyOnWriteArrayList<Long>()
    val gyros = CopyOnWriteArrayList<Long>()
    val pressures = CopyOnWriteArrayList<Float>()
    val rows = CopyOnWriteArrayList<DoubleArray>()
    override fun start(about: RecordingInfo) { this.about = about; state = RecorderState(RecorderMode.RUNNING) }
    override fun stop() { state = RecorderState() }
    override fun pause(hot: Boolean) { this.hot = hot; if (state.mode != RecorderMode.OFF) state = RecorderState(if (hot) RecorderMode.PAUSED_HOT else RecorderMode.RUNNING) }
    override fun picture(frame: Frame) { pictures++ }
    override fun accel(nanos: Long, x: Float, y: Float, z: Float) { accels += nanos }
    override fun gyro(nanos: Long, x: Float, y: Float, z: Float) { gyros += nanos }
    override fun gps(nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float, heading: Float, accuracy: Float, speedAccuracy: Float) { fixes++ }
    override fun pressure(nanos: Long, hpa: Float) { pressures += hpa }
    override fun slam(row: DoubleArray) { rows += row }
    override fun close() { stop(); closed = true }
}

internal class FakeRecordings : RecordingStore {
    override val all = MutableStateFlow(listOf(OffRoadRecording("a", 1, 60, 1000), OffRoadRecording("b", 2, 30, 500)))
    override suspend fun delete(id: String) { all.value = all.value.filter { it.id != id } }
    override suspend fun deleteAll() { all.value = emptyList() }
    override suspend fun share(id: String): String? = "content://$id".takeIf { all.value.any { r -> r.id == id } }
}
