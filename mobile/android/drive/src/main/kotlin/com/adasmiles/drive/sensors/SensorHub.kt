package com.adasmiles.drive.sensors

import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.os.SystemClock
import com.adasmiles.drive.LiveEngine

/** Gets every sample as the sensor gives it, each with its own time, in the axes of the camera picture. Sensor thread: be quick. */
internal interface RawTap {
    fun accel(nanos: Long, x: Float, y: Float, z: Float)
    fun gyro(nanos: Long, x: Float, y: Float, z: Float)
    fun pressure(nanos: Long, hpa: Float)
}

/** Accelerometer, gyroscope and barometer, straight to the engine; for the off-road mode also at full speed. */
internal class SensorHub(
    context: Context,
    private val turn: MountTurn,
    private val engine: LiveEngine,
    private val onTurned: () -> Unit,
) : SensorEventListener {
    private val manager = context.getSystemService(SensorManager::class.java)
    private val accelerometer = manager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)
    /** The engine learns the zero error itself, so the plain gyroscope is as good as the calibrated one. */
    private val gyroscope = manager.getDefaultSensor(Sensor.TYPE_GYROSCOPE)
        ?: manager.getDefaultSensor(Sensor.TYPE_GYROSCOPE_UNCALIBRATED)
    private val barometer = manager.getDefaultSensor(Sensor.TYPE_PRESSURE)
    private val shake = ShakeMeter()
    private val merger = ImuMerger(turn, gyroscope != null) { t, a, g -> engine.imu(t, a[0], a[1], a[2], g[0], g[1], g[2]) }
    private var thread: HandlerThread? = null
    @Volatile private var lastEvent = 0L
    @Volatile private var fast: Fast? = null

    val hasGyroscope get() = gyroscope != null
    /** Shaking [m/s²]; null while the accelerometer is silent. */
    val shaking: Float? get() = shake.level.takeIf { SystemClock.elapsedRealtimeNanos() - lastEvent < 2_000_000_000L }

    @Synchronized fun start() {
        if (thread != null) return
        val t = HandlerThread("miles-sensors", Process.THREAD_PRIORITY_MORE_FAVORABLE).also { it.start(); thread = it }
        val handler = Handler(t.looper)
        // Report latency 0: batched samples would arrive too late to be of use.
        accelerometer?.let { manager.registerListener(this, it, PERIOD_US, 0, handler) }
        gyroscope?.let { manager.registerListener(this, it, PERIOD_US, 0, handler) }
        barometer?.let { manager.registerListener(this, it, PRESSURE_PERIOD_US, 0, handler) }
    }

    @Synchronized fun stop() {
        raw(null)
        manager.unregisterListener(this)
        thread?.quitSafely()
        thread = null
    }

    /** From now on `tap` gets 200 samples per second of both sensors; null = no more. Everything else stays as it is. */
    @Synchronized fun raw(tap: RawTap?) {
        fast?.let(manager::unregisterListener)
        fast = null
        val t = thread ?: return
        if (tap == null) return
        val f = Fast(tap)
        fast = f
        val handler = Handler(t.looper)
        for (s in listOfNotNull(accelerometer, gyroscope)) manager.registerListener(f, s, RAW_PERIOD_US, 0, handler)
    }

    /** A listener of its own: so the other one goes on without a gap. */
    private inner class Fast(val tap: RawTap) : SensorEventListener {
        private val v = FloatArray(3)
        val accels = Thinner()
        val gyros = Thinner()

        override fun onSensorChanged(e: SensorEvent) {
            if (e.values.size < 3 || !e.values.all { it.isFinite() }) return
            MountAxes.toCamera(e.values[0], e.values[1], e.values[2], turn.degrees, v)
            when (e.sensor.type) {
                Sensor.TYPE_ACCELEROMETER -> tap.accel(e.timestamp, v[0], v[1], v[2])
                Sensor.TYPE_GYROSCOPE, Sensor.TYPE_GYROSCOPE_UNCALIBRATED -> tap.gyro(e.timestamp, v[0], v[1], v[2])
            }
        }
        override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) = Unit
    }

    fun substituteYaw(rate: Float) { merger.substituteYaw = rate }

    override fun onSensorChanged(e: SensorEvent) {
        val v = e.values
        if (v.isEmpty() || !v[0].isFinite()) return
        // Android gives every listener the samples of the fastest one.
        val f = fast
        when (e.sensor.type) {
            Sensor.TYPE_ACCELEROMETER -> {
                if (f != null && !f.accels.take(e.timestamp)) return
                lastEvent = SystemClock.elapsedRealtimeNanos()
                shake.add(v[0], v[1], v[2])
                if (merger.accelerometer(e.timestamp, v[0], v[1], v[2])) onTurned()
            }
            Sensor.TYPE_GYROSCOPE, Sensor.TYPE_GYROSCOPE_UNCALIBRATED -> if (f == null || f.gyros.take(e.timestamp)) merger.gyroscope(e.timestamp, v[0], v[1], v[2])
            // Outside this range no car drives: broken sensor.
            Sensor.TYPE_PRESSURE -> if (v[0] in 500f..1100f) { engine.pressure(e.timestamp, v[0]); f?.tap?.pressure(e.timestamp, v[0]) }
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) = Unit

    private companion object {
        const val PERIOD_US = 10_000
        const val RAW_PERIOD_US = 5_000
        const val PRESSURE_PERIOD_US = 100_000
    }
}
