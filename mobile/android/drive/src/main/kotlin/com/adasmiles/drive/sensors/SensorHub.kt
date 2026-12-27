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

/** Accelerometer, gyroscope and barometer at full speed, straight to the engine. */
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

    val hasGyroscope get() = gyroscope != null
    /** Shaking [m/s²]; null while the accelerometer is silent. */
    val shaking: Float? get() = shake.level.takeIf { SystemClock.elapsedRealtimeNanos() - lastEvent < 2_000_000_000L }

    fun start() {
        if (thread != null) return
        val t = HandlerThread("miles-sensors", Process.THREAD_PRIORITY_MORE_FAVORABLE).also { it.start(); thread = it }
        val handler = Handler(t.looper)
        // Report latency 0: batched samples would arrive too late to be of use.
        accelerometer?.let { manager.registerListener(this, it, PERIOD_US, 0, handler) }
        gyroscope?.let { manager.registerListener(this, it, PERIOD_US, 0, handler) }
        barometer?.let { manager.registerListener(this, it, PRESSURE_PERIOD_US, 0, handler) }
    }

    fun stop() {
        manager.unregisterListener(this)
        thread?.quitSafely()
        thread = null
    }

    fun substituteYaw(rate: Float) { merger.substituteYaw = rate }

    override fun onSensorChanged(e: SensorEvent) {
        val v = e.values
        if (v.isEmpty() || !v[0].isFinite()) return
        when (e.sensor.type) {
            Sensor.TYPE_ACCELEROMETER -> {
                lastEvent = SystemClock.elapsedRealtimeNanos()
                shake.add(v[0], v[1], v[2])
                if (merger.accelerometer(e.timestamp, v[0], v[1], v[2])) onTurned()
            }
            Sensor.TYPE_GYROSCOPE, Sensor.TYPE_GYROSCOPE_UNCALIBRATED -> merger.gyroscope(e.timestamp, v[0], v[1], v[2])
            // Outside this range no car drives: broken sensor.
            Sensor.TYPE_PRESSURE -> if (v[0] in 500f..1100f) engine.pressure(e.timestamp, v[0])
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) = Unit

    private companion object {
        const val PERIOD_US = 10_000
        const val PRESSURE_PERIOD_US = 100_000
    }
}
