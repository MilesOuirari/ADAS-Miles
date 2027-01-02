package com.adasmiles.drive.sensors

import android.app.Application
import android.hardware.Sensor
import android.hardware.SensorManager
import android.os.Looper
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.drive.FakeEngine
import com.adasmiles.drive.Steps
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Shadows.shadowOf
import org.robolectric.shadows.SensorEventBuilder
import org.robolectric.shadows.ShadowSensor
import kotlin.random.Random

/** The sensors of a phone, 200 samples per second, never exactly in time. */
@RunWith(AndroidJUnit4::class)
class SensorHubTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val manager = shadowOf(app.getSystemService(SensorManager::class.java))
    private val accelerometer = ShadowSensor.newInstance(Sensor.TYPE_ACCELEROMETER)
    private val gyroscope = ShadowSensor.newInstance(Sensor.TYPE_GYROSCOPE)
    private val barometer = ShadowSensor.newInstance(Sensor.TYPE_PRESSURE)
    private val engine = FakeEngine(Steps())
    private lateinit var hub: SensorHub

    private class Tap : RawTap {
        val accels = mutableListOf<Pair<Long, List<Float>>>()
        val gyros = mutableListOf<Pair<Long, List<Float>>>()
        var pressures = 0
        override fun accel(nanos: Long, x: Float, y: Float, z: Float) { accels += nanos to listOf(x, y, z) }
        override fun gyro(nanos: Long, x: Float, y: Float, z: Float) { gyros += nanos to listOf(x, y, z) }
        override fun pressure(nanos: Long, hpa: Float) { pressures++ }
    }

    @Before fun begin() {
        listOf(accelerometer, gyroscope, barometer).forEach(manager::addSensor)
        hub = SensorHub(app, MountTurn(90), engine) {}
        hub.start()
    }

    @After fun end() = hub.stop()

    private fun send(sensor: Sensor, nanos: Long, vararg v: Float) =
        manager.sendSensorEventToListeners(SensorEventBuilder.newBuilder().setSensor(sensor).setTimestamp(nanos).setValues(v).build())

    private val random = Random(4)
    private var clock = 1_000_000_000_000L

    /** Both sensors run by themselves. Returns the times of the samples. */
    private fun feel(seconds: Int, perSecond: Int = 200): Pair<List<Long>, List<Long>> {
        val step = 1_000_000_000L / perSecond
        val begin = clock
        clock += seconds * 1_000_000_000L
        // Up to 1.5 ms early or late, as on phones that do other things at the same time.
        fun times(off: Long) = List(seconds * perSecond) { begin + off + it * step + random.nextLong(-1_500_000, 1_500_000) }
        val accels = times(0)
        val gyros = times(2_000_000)
        for ((t, sensor) in (accels.map { it to accelerometer } + gyros.map { it to gyroscope }).sortedBy { it.first }) {
            if (sensor === accelerometer) send(sensor, t, 9.8f, 0.5f, 0.25f) else send(sensor, t, 0.1f, 0.2f, 0.3f)
        }
        return accels to gyros
    }

    @Test fun `every sample arrives, in order and in the axes of the camera`() {
        val tap = Tap()
        hub.raw(tap)
        val (accels, gyros) = feel(10)
        send(barometer, clock, 950f)
        assertEquals(accels, tap.accels.map { it.first })
        assertEquals(gyros, tap.gyros.map { it.first })
        assertEquals(tap.accels.map { it.first }.sorted(), tap.accels.map { it.first })
        val out = FloatArray(3)
        MountAxes.toCamera(9.8f, 0.5f, 0.25f, 90, out)
        assertEquals(setOf(out.toList()), tap.accels.map { it.second }.toSet())
        assertEquals(1, tap.pressures)
        val merged = engine.samples.size / 10
        assertTrue("$merged per second", merged in 90..125)
        assertTrue("never close together", engine.samples.zipWithNext { a, b -> b - a }.all { it >= 7_000_000 })
        // The last sensor with another time scale or a new start must not stop everything.
        clock -= 5_000_000_000
        feel(1)
        assertTrue(engine.samples.size > merged * 10 + 80)
    }

    @Test fun `without the mode nothing changes`() {
        val (accels, _) = feel(2, 100)
        assertEquals("all but the first, which has no turning rate yet", accels.drop(1), engine.samples.toList())
        val tap = Tap()
        hub.raw(tap)
        feel(1)
        hub.raw(null)
        val got = tap.accels.size
        val before = engine.samples.size
        val (again, _) = feel(2, 200)
        assertEquals("no more", got, tap.accels.size)
        assertEquals("a phone that gives more than it was asked for is no concern of the mode", again, engine.samples.drop(before))
    }

    @Test fun `slow sensors lose nothing`() {
        hub.raw(Tap())
        feel(2, 100)
        assertEquals("all but the first", 199, engine.samples.size)
    }

    @Test fun `the end`() {
        val tap = Tap()
        hub.raw(tap)
        hub.stop()
        assertFalse(manager.hasListener(null))
        feel(1)
        assertEquals(0, tap.accels.size + engine.samples.size)
        hub.raw(tap)
        feel(1)
        assertEquals("the sensors sleep", 0, tap.accels.size)
        shadowOf(Looper.getMainLooper()).idle()
    }

    @Test fun `a phone without gyroscope`() {
        hub.stop()
        manager.removeSensor(gyroscope)
        hub = SensorHub(app, MountTurn(90), engine) {}
        hub.start()
        val tap = Tap()
        hub.raw(tap)
        for (k in 0 until 400) send(accelerometer, clock + k * 5_000_000L, 9.8f, 0f, 0f)
        assertEquals(400, tap.accels.size)
        assertEquals(0, tap.gyros.size)
        assertEquals(200, engine.samples.size)
    }
}
