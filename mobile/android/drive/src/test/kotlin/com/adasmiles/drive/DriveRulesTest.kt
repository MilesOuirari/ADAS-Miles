package com.adasmiles.drive

import android.content.pm.ServiceInfo
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class DriveRulesTest {
    /** Runs one second per step; returns when the drive ended, or null. */
    private fun ends(seconds: Int, shaking: Float? = 0f, charging: Boolean = false, gone: (Int) -> Boolean = { false }, speed: (Int) -> Float?): Int? {
        val w = ParkedWatch()
        return (0..seconds).firstOrNull { w.update(1000.0 + it, speed(it), shaking, charging, gone(it)) }
    }

    @Test fun `parking ends the drive after five minutes`() {
        assertEquals(100 + 300, ends(1000) { if (it <= 100) 14f else 0f })
    }

    @Test fun `a traffic jam does not`() {
        // Creeps forward every four minutes.
        assertNull(ends(3600) { if (it % 240 < 5) 3f else 0.2f })
    }

    @Test fun `rolling along at walking speed in a jam is driving`() {
        assertNull(ends(3600, shaking = 0.4f) { 1.5f })
        assertEquals("GPS wanders a little while the car stands", 300, ends(1000, shaking = 0.02f) { 0.7f })
    }

    @Test fun `charging makes the wait longer but not endless`() {
        assertNull(ends(3500, charging = true) { 0f })
        assertEquals(3600, ends(4000, charging = true) { 0f })
    }

    @Test fun `walking away with the phone is not driving`() {
        assertEquals(100 + 300, ends(1000, shaking = 3f) { if (it <= 100) 14f else 1.5f })
    }

    @Test fun `with unknown speed shaking decides`() {
        assertNull("tunnel or broken GPS while driving", ends(2000, shaking = 0.8f) { null })
        assertEquals("garage", 300, ends(2000, shaking = 0.02f) { null })
        assertEquals("no sensor at all", 300, ends(2000, shaking = null) { null })
    }

    @Test fun `switching the car off ends the drive soon`() {
        assertEquals(120, ends(1000, gone = { it >= 100 }) { if (it <= 100) 5f else 0f })
        assertEquals("parked first, then switched off", 160, ends(1000, gone = { it >= 140 }) { if (it <= 100) 5f else 0f })
    }

    @Test fun `a lost connection while driving is no reason to stop`() {
        assertNull(ends(1000, gone = { it >= 100 }) { 20f })
        assertNull("connection came back", ends(300, gone = { it in 100..110 }) { if (it < 100) 20f else 0f })
    }

    @Test fun `the drive ended where the car stopped`() {
        val w = ParkedWatch()
        for (i in 0..200) w.update(1000.0 + i, if (i <= 77) 10f else 0f, 0f, false, false)
        assertEquals(1077.0, w.lastMoved, 0.0)
    }

    private fun incidents(vararg steps: Triple<Double, Float, AlertLevel>): Int {
        val t = IncidentTrigger()
        return steps.count { (time, a, level) -> t.update(Reading(time, acceleration = a, alert = Alert(AlertKind.CLOSING_IN, level, 1, 1))) }
    }

    @Test fun `only a critical warning with strong braking is an incident`() {
        val none = AlertLevel.NONE; val critical = AlertLevel.CRITICAL
        assertEquals(0, incidents(Triple(10.0, -7f, none), Triple(10.1, -7f, none)))
        assertEquals(0, incidents(Triple(10.0, -2f, critical), Triple(12.0, 0f, none)))
        assertEquals("braked after the warning", 1, incidents(Triple(10.0, 0f, critical), Triple(11.5, -6f, none), Triple(11.6, -6f, none)))
        assertEquals("warned while braking", 1, incidents(Triple(10.0, -6f, none), Triple(12.0, 0f, critical)))
        assertEquals("too far apart", 0, incidents(Triple(10.0, 0f, critical), Triple(14.0, -6f, none)))
        assertEquals("again after half a minute", 2, incidents(Triple(10.0, -6f, critical), Triple(20.0, -6f, critical), Triple(41.0, -6f, critical)))
        assertEquals("caution is not enough", 0, incidents(Triple(10.0, -6f, AlertLevel.CAUTION)))
    }

    @Test fun `very hard braking is an incident without any warning`() {
        fun braking(a: Float, seconds: Double) = incidents(*Array((seconds * 10).toInt()) { Triple(10 + it * 0.1, a, AlertLevel.NONE) })
        assertEquals("once, however long it lasts", 1, braking(-7f, 2.0))
        assertEquals("a pothole", 0, braking(-9f, 0.2))
        assertEquals("firm, but not an emergency", 0, braking(-5.5f, 2.0))
    }

    @Test fun `service types follow the permissions and the Android version`() {
        val camera = ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
        val location = ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION
        assertEquals(camera or location, DriveService.serviceTypes(36, camera = true, location = true))
        assertEquals(location, DriveService.serviceTypes(36, camera = false, location = true))
        assertEquals(camera, DriveService.serviceTypes(30, camera = true, location = false))
        assertEquals("Android 10 knows no camera type", location, DriveService.serviceTypes(29, camera = true, location = true))
        assertNull(DriveService.serviceTypes(36, camera = false, location = false))
    }

    @Test fun `only without Pro the speed warning is silent, all others stay`() {
        assertEquals(Settings(), within(Settings(), ProStatus(ProKind.TRIAL, 3)))
        assertEquals("not yet known counts as Pro", Settings(), within(Settings(), ProStatus()))
        assertEquals(Settings(warnSpeeding = false), within(Settings(), ProStatus(ProKind.FREE)))
    }
}
