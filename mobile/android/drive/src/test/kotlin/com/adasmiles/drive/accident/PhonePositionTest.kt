package com.adasmiles.drive.accident

import android.Manifest
import android.app.Application
import android.location.Location
import android.location.LocationManager
import android.os.SystemClock
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Reading
import com.adasmiles.drive.sensors.Fix
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.async
import kotlinx.coroutines.delay
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Shadows.shadowOf

@RunWith(AndroidJUnit4::class)
class PhonePositionTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val manager = shadowOf(app.getSystemService(LocationManager::class.java))
    private var reading: Reading? = null
    private val finder = PhonePosition(app) { reading }

    @Before fun receiver() { manager.setProviderEnabled(LocationManager.GPS_PROVIDER, true) }

    private fun allow() = shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION)
    private fun listening() = manager.getLegacyLocationRequests(LocationManager.GPS_PROVIDER).size + manager.getLocationRequests(LocationManager.GPS_PROVIDER).size
    private fun arrive(lat: Double, accuracy: Float) {
        SystemClock.setCurrentTimeMillis(SystemClock.uptimeMillis() + 1000)
        manager.simulateLocation(Location(LocationManager.GPS_PROVIDER).apply {
            latitude = lat; longitude = 10.3; this.accuracy = accuracy; time = System.currentTimeMillis(); elapsedRealtimeNanos = SystemClock.elapsedRealtimeNanos()
        })
    }

    @Test fun `without permission there is no position and no question`() = runTest {
        assertNull(finder.find())
        assertEquals(0, listening())
    }

    @Test fun `waits for a good position and switches the receiver off`() = runBlocking {
        allow()
        val found = async(Dispatchers.Default) { finder.find() }
        while (listening() == 0) delay(5)
        arrive(47.1, 60f)
        delay(100)
        assertTrue("60 m are not good enough yet", found.isActive)
        arrive(47.2, 8f)
        assertEquals(47.2, found.await()!!.lat, 0.0)
        assertEquals(0, listening())
    }

    @OptIn(ExperimentalCoroutinesApi::class)
    @Test fun `after the time limit nothing or the best so far`() = runTest {
        allow()
        // Virtual time: the limit passes at once.
        assertNull(finder.find())
        assertEquals("the receiver is off", 0, listening())
        assertEquals(PhonePosition.LIMIT_MS, testScheduler.currentTime)
    }

    @Test fun `the running drive knows best, a demo knows nothing`() = runTest {
        reading = Reading(0.0, latitude = 48.5, longitude = 11.5)
        assertEquals(48.5, finder.find()!!.lat, 0.0)
        reading = Reading(0.0, latitude = 48.5, longitude = 11.5, demo = true)
        assertNull(finder.find())
        reading = Reading(0.0)
        assertNull(finder.find())
    }

    @Test fun `the more exact position wins, the newer one if they are equal`() {
        fun fix(lat: Double, accuracy: Float) = Fix(0, lat, 0.0, 0f, 0f, 0f, accuracy, 0f)
        fun best(vararg f: Fix) = f.fold(null as Fix?, PhonePosition::better)!!.lat
        assertEquals(2.0, best(fix(1.0, 50f), fix(2.0, 20f), fix(3.0, 30f)), 0.0)
        assertEquals(3.0, best(fix(1.0, 50f), fix(2.0, 20f), fix(3.0, 20f)), 0.0)
        assertEquals("known beats unknown", 2.0, best(fix(1.0, Float.NaN), fix(2.0, 90f), fix(3.0, Float.NaN)), 0.0)
        assertEquals(2.0, best(fix(1.0, Float.NaN), fix(2.0, Float.NaN)), 0.0)
    }
}
