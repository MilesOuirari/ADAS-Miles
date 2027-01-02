package com.adasmiles.drive

import android.os.Looper
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.drive.alerts.Cue
import com.adasmiles.drive.alerts.Speaker
import com.adasmiles.drive.camera.Frame
import com.adasmiles.drive.camera.RoadCamera
import com.adasmiles.drive.offroad.FakeOffRoad
import com.adasmiles.drive.sensors.MountTurn
import com.adasmiles.engine.DriveNets
import com.adasmiles.engine.Source
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import kotlinx.coroutines.withTimeoutOrNull
import org.robolectric.Shadows.shadowOf
import java.io.File
import java.util.concurrent.CopyOnWriteArrayList

/** Time that moves only when a test says so; every step of a drive waits for it. */
internal class Steps(var seconds: Double = 5000.0, val wall: Long = 1_780_000_000_000) {
    private val permits = Channel<Unit>()
    private val began = seconds
    val pause: suspend (Long) -> Unit = { ms -> permits.receive(); seconds += ms / 1000.0 }
    val nanos: () -> Long = { (seconds * 1e9).toLong() }
    val millis: () -> Long = { wall + ((seconds - began) * 1000).toLong() }

    /** Lets the running drive make so many steps. */
    fun run(steps: Int) = repeat(steps) {
        runBlocking { withTimeout(10_000) { permits.send(Unit) } }
        shadowOf(Looper.getMainLooper()).idle()
    }

    /** Lets time pass for a drive that may end by itself: then nobody waits for the next step any more. */
    fun pass(duration: Int, goesOn: () -> Boolean) {
        val end = seconds + duration
        var missed = 0
        while (goesOn() && seconds < end) {
            missed = if (runBlocking { withTimeoutOrNull(100) { permits.send(Unit) } } == null) missed + 1 else 0
            if (missed == 100) throw AssertionError("the drive neither goes on nor ends")
            shadowOf(Looper.getMainLooper()).idle()
        }
    }

    /** Waits for work on other threads, up to ten seconds. */
    fun until(what: String, condition: () -> Boolean) {
        val end = System.nanoTime() + 10_000_000_000
        while (!condition()) {
            if (System.nanoTime() > end) throw AssertionError("never happened: $what")
            shadowOf(Looper.getMainLooper()).idle()
            Thread.sleep(2)
        }
    }
}

internal class FakeEngine(private val steps: Steps) : LiveEngine {
    val calls = CopyOnWriteArrayList<String>()
    /** Times of what the engine gets from the sensors, merged. */
    val samples = CopyOnWriteArrayList<Long>()
    @Volatile var now = Reading(0.0)
    @Volatile var loads: (String) -> Boolean = { true }
    @Volatile var signsLoad = true
    @Volatile var roadLoads = true
    @Volatile var pose: FloatArray? = null
    @Volatile var tier = -1
    @Volatile var street = -1
    @Volatile var nets = DriveNets()
    @Volatile var lat = 48.0
    override val scene: Source? get() = null

    override fun reading(seconds: Double): Reading = now.copy(time = seconds)
    override fun start(nets: DriveNets, threads: Int): Boolean {
        this.nets = nets
        calls += "start:${nets.users}"
        return loads(nets.users) && (signsLoad || nets.signs.isEmpty())
    }
    override fun configure(car: CarProfile, settings: Settings) { calls += "configure:${settings.sensitivity}" }
    override fun cameraOnly(road: String, threads: Int): Boolean { calls += "cameraOnly:$road"; return roadLoads || road.isEmpty() }
    override val offRoad = FakeOffRoad(calls)
    override fun tier(tier: Int, street: Int) { this.tier = tier; this.street = street }
    override fun imu(nanos: Long, ax: Float, ay: Float, az: Float, gx: Float, gy: Float, gz: Float) { samples += nanos }
    override fun gps(nanos: Long, lat: Double, lon: Double, altitude: Float, speed: Float, heading: Float, accuracy: Float, speedAccuracy: Float) { calls += "gps" }
    override fun pressure(nanos: Long, hpa: Float) = Unit
    override fun picture(frame: Frame): Boolean { calls += "picture"; return true }
    override fun pose() = pose
    override fun restorePose(pose: FloatArray) { calls += "restorePose" }
    override fun recalibrate() { calls += "recalibrate" }
    override fun startTrip(path: String, info: String): Boolean {
        check(info.all { it in ' '..'~' }) { info }
        calls += "startTrip"
        File(path).writeText("recording")
        return true
    }
    override fun stopTrip(): Boolean { calls += "stopTrip"; return true }
    override fun close() { calls += "close" }
}

internal class FakeDemo : LiveSource {
    var closed = false
    override val scene: Source? get() = null
    override fun reading(seconds: Double) = Reading(seconds, demo = true, speed = 20f)
    override fun close() { closed = true }
}

internal class FakeCamera(val turn: MountTurn, val onFrame: (Frame) -> Unit) : RoadCamera {
    @Volatile var isOpen = false
    @Volatile var opened = 0
    @Volatile var tier = -1
    override var problem: Problem? = null
    override fun open() { check(Looper.myLooper() == Looper.getMainLooper()); isOpen = true; opened++ }
    override fun close() { check(Looper.myLooper() == Looper.getMainLooper()); isOpen = false }
    override fun second() = Unit
    override fun tier(tier: Int) { this.tier = tier }
    @Volatile var offRoad = false
    override fun offRoad(on: Boolean) { offRoad = on }
}

internal class FakeSpeaker : Speaker {
    val played = CopyOnWriteArrayList<Cue>()
    @Volatile var isOpen = false
    @Volatile var muted = false
    override fun open() { isOpen = true }
    override fun play(cue: Cue) { played += cue }
    override fun inCall() = false
    override fun muted() = muted
    override fun close() { isOpen = false }
}
