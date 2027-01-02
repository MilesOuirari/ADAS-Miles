package com.adasmiles.drive

import android.content.pm.ServiceInfo
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.ProKind
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.drive.ParkedWatch.Course.DRIVING
import com.adasmiles.drive.ParkedWatch.Course.OVER
import com.adasmiles.drive.ParkedWatch.Course.WAITING
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.assertNull
import org.junit.Test

class DriveRulesTest {
    private val NOTHING = emptyList<Pair<Int, ParkedWatch.Course>>()

    /** Runs one second per step until the drive is over; returns every change with its second. */
    private fun courses(
        seconds: Int, shaking: (Int) -> Float? = { 0f }, charging: (Int) -> Boolean = { false }, gone: (Int) -> Boolean = { false }, gravity: (Int) -> FloatArray? = { null },
        offRoad: Boolean = false, speed: (Int) -> Float?,
    ): List<Pair<Int, ParkedWatch.Course>> {
        val w = ParkedWatch()
        val all = mutableListOf<Pair<Int, ParkedWatch.Course>>()
        for (i in 0..seconds) {
            val c = w.update(1000.0 + i, speed(i), shaking(i), charging(i), gone(i), gravity(i), offRoad)
            if (c != (all.lastOrNull()?.second ?: DRIVING)) all += i to c
            if (c == OVER) break
        }
        return all
    }

    @Test fun `after five minutes the drive waits, after 45 it is over`() {
        assertEquals(listOf(100 + 300 to WAITING, 100 + 2700 to OVER), courses(5000) { if (it <= 100) 14f else 0f })
    }

    @Test fun `when the traffic moves off again the drive goes on at once`() {
        assertEquals(listOf(400 to WAITING, 1500 to DRIVING), courses(1700) { if (it <= 100 || it >= 1500) 14f else 0f })
        assertEquals("rolling is enough", listOf(400 to WAITING, 1500 to DRIVING), courses(1700, shaking = { 0.2f }) { if (it <= 100 || it >= 1500) 1.2f else 0f })
        assertEquals("closed again: another 45 minutes", listOf(400 to WAITING, 1500 to DRIVING, 1820 to WAITING, 1520 + 2700 to OVER), courses(5000) { if (it <= 100 || it in 1500..1520) 14f else 0f })
    }

    @Test fun `a traffic jam does not even make it wait`() {
        // Creeps forward every four minutes.
        assertEquals(NOTHING, courses(3600) { if (it % 240 < 5) 3f else 0.2f })
    }

    @Test fun `rolling along at walking speed in a jam is driving`() {
        assertEquals(NOTHING, courses(3600, shaking = { 0.4f }) { 1.5f })
        assertEquals("GPS wanders a little while the car stands", listOf(300 to WAITING), courses(1000, shaking = { 0.02f }) { 0.7f })
    }

    @Test fun `charging keeps everything on, but not endlessly`() {
        assertEquals(listOf(3600 to OVER), courses(4000, charging = { true }) { 0f })
        assertEquals("plugged in while waiting", listOf(300 to WAITING, 600 to DRIVING, 3600 to OVER), courses(4000, charging = { it >= 600 }) { 0f })
        assertEquals("unplugged after an hour's rest", listOf(3000 to OVER), courses(4000, charging = { it < 3000 }) { 0f })
    }

    @Test fun `walking around with the phone is not driving`() {
        assertEquals(listOf(100 + 300 to WAITING, 100 + 2700 to OVER), courses(5000, shaking = { 3f }) { if (it <= 100) 14f else 1.5f })
    }

    @Test fun `off the road creeping and shaking are driving`() {
        val usual = { _: Int -> floatArrayOf(0f, 9.5f, 2.4f) }
        assertEquals("hard shaking looks like steps on a road", listOf(300 to WAITING), courses(1000, shaking = { 2f }, gravity = usual) { 1.2f })
        assertEquals(NOTHING, courses(1199, shaking = { 2f }, gravity = usual, offRoad = true) { 1.2f })
        assertEquals("the phone charges", NOTHING, courses(3600, shaking = { 2f }, charging = { true }, gravity = usual, offRoad = true) { 1.2f })
        assertEquals("a better piece now and then", NOTHING, courses(7200, shaking = { 2f }, gravity = usual, offRoad = true) { if (it % 900 < 5) 3f else 1.2f })
        assertEquals("over stones", NOTHING, courses(3600, gravity = usual, offRoad = true) { 0.6f })
        assertEquals("the engine runs, for example in a rest", NOTHING, courses(3600, shaking = { 0.4f }, gravity = usual, offRoad = true) { 0f })
        assertEquals("parked", listOf(100 + 300 to WAITING, 100 + 2700 to OVER), courses(5000, gravity = usual, offRoad = true) { if (it <= 100) 3f else 0.1f })
        assertEquals("taken along on foot", listOf(100 + 300 to WAITING, 100 + 2700 to OVER),
            courses(5000, shaking = { if (it <= 100) 1f else 3f }, gravity = { if (it <= 100) usual(0) else floatArrayOf(3f, -9f, -2f) }, offRoad = true) { if (it <= 100) 3f else 1.5f })
    }

    @Test fun `off the road too the drive ends for who walks around with the phone upright`() {
        val usual = { _: Int -> floatArrayOf(0f, 9.5f, 2.4f) }
        fun foot(gone: Boolean) = courses(6000, shaking = { if (it <= 100) 1f else if (it % 200 < 20) 0.5f else 2f }, gone = { gone && it > 100 }, gravity = usual, offRoad = true) { if (it <= 100) 3f else if (it % 200 < 20) 0f else 1.5f }
        assertEquals("the radio of the car is gone", listOf(100 + 300 to WAITING, 100 + 2700 to OVER), foot(gone = true))
        val alone = foot(gone = false)
        assertEquals(listOf(WAITING, OVER), alone.map { it.second })
        assertTrue("$alone", alone[0].first in 1300..1700 && alone[1].first in 3700..4200)
        assertEquals("only the radio was switched off", NOTHING, courses(3600, shaking = { 0.5f }, gone = { it > 100 }, gravity = usual, offRoad = true) { 1.2f })
        assertEquals("on better ground", listOf(400 to WAITING, 900 to DRIVING), courses(1000, shaking = { 2f }, gone = { it > 100 }, gravity = usual, offRoad = true) { if (it in 101..899) 1.5f else 3f })
    }

    @Test fun `with unknown speed shaking decides`() {
        assertEquals("tunnel or broken GPS while driving", NOTHING, courses(2000, shaking = { 0.8f }) { null })
        assertEquals("garage", listOf(300 to WAITING), courses(2000, shaking = { 0.02f }) { null })
        assertEquals("no sensor at all", listOf(300 to WAITING), courses(2000, shaking = { null }) { null })
        assertEquals("closed tunnel that opens", listOf(300 to WAITING, 1000 to DRIVING), courses(1200, shaking = { if (it < 1000) 0.02f else 0.5f }) { null })
    }

    // Out of the car with the phone

    private val inHolder = floatArrayOf(0f, 9.5f, 2.4f)
    private val inPocket = floatArrayOf(3f, -9f, -2f)
    /** Drives, stands from 100 on, walks around with the phone from 350 to 900. */
    private fun walk(seconds: Int, afterwards: FloatArray, again: Int = 1000, shaking: Float = 0.4f, speed: (Int) -> Float?) = courses(
        seconds, shaking = { if (it in 350 until 900) 2.5f else if (it in 100 until again) 0.02f else shaking }, gravity = { if (it < 350) inHolder else if (it < 900) inPocket else afterwards },
    ) { if (it <= 100) 14f else if (it in 350 until 900) 1.4f else if (it < again) 0f else speed(it) }

    @Test fun `who stretches his legs with the phone and puts it back drives on`() {
        assertEquals(listOf(400 to WAITING, 1000 to DRIVING), walk(1300, inHolder) { 3f })
        // It never sits quite as before, and the car pushes while it drives off.
        assertEquals(listOf(400 to WAITING, 1000 to DRIVING), walk(1300, floatArrayOf(1f, 8f, 6.5f)) { 3f })
        assertEquals("in a tunnel", listOf(400 to WAITING, 1000 to DRIVING), walk(1300, inHolder) { null })
    }

    @Test fun `who takes the train has left the car`() {
        assertEquals("at 25 km/h", listOf(400 to WAITING, 1007 to OVER), walk(3000, inPocket) { (it - 1000f).coerceAtMost(30f) })
        assertEquals("an underground without GPS wakes nothing", listOf(400 to WAITING, 100 + 2700 to OVER), walk(4000, inPocket) { null })
    }

    /** Nobody has pressed the button. Without GPS all the phone feels of a day at work is steps and hands. */
    @Test fun `who parks in a garage and keeps the phone has left the car`() {
        fun walks(s: Int) = s in 130 until 250 || (s > 250 && s % 1800 < 60)
        fun day(charging: (Int) -> Boolean) = courses(
            8 * 3600, shaking = { if (walks(it)) 2.5f else if (it <= 100 || it % 600 < 20) 0.5f else 0.05f }, charging = charging,
            gravity = { if (it < 130) inHolder else if (walks(it)) inPocket else floatArrayOf(9f, 2f, 3f) },
        ) { if (it <= 100) 14f else if (it < 130) 0f else null }
        val over = listOf(400 to WAITING, 100 + 2700 to OVER)
        assertEquals(over, day { false })
        assertEquals("charged at the desk", over, day { it >= 300 })
        assertEquals("plugged in while it waits", over, day { it >= 900 })
    }

    @Test fun `a phone that was only taken out goes on with the car`() {
        fun lap(speed: Float) = courses(1200, shaking = { 0.1f }, gravity = { if (it < 500) inHolder else inPocket }) { if (it <= 100) 14f else if (it < 1000) 0f else speed }
        assertEquals(listOf(400 to WAITING, 1000 to DRIVING), lap(3f))
        assertEquals("until the car is clearly driving it may be a hand", listOf(400 to WAITING), lap(1.5f))
    }

    @Test fun `a phone back in its holder counts as never taken`() {
        // A passenger holds it when the traffic moves off again.
        val all = courses(1200, shaking = { if (it in 350 until 900) 2.5f else 0.1f }, gravity = { if (it in 350 until 900 || it >= 1000) inPocket else inHolder }) { if (it <= 100) 14f else if (it < 1000) 0f else 10f }
        assertEquals(listOf(400 to WAITING, 1000 to DRIVING), all)
    }

    @Test fun `within five minutes the phone may be anywhere`() {
        // Paid for petrol with it, then thrown it onto the seat.
        assertEquals(NOTHING, courses(1000, shaking = { if (it in 120..250) 2.5f else 0.3f }, gravity = { if (it < 120) inHolder else inPocket }) { if (it in 101..280) 0.5f else 14f })
    }

    /** Drives until 100, then the car's Bluetooth is gone from [gone] on; the phone leaves the holder at [out] and is carried away. */
    private fun leave(gone: Int, out: Int, seconds: Int = 1000) = courses(
        seconds, shaking = { if (it in out until out + 60) 2.5f else 0.02f }, gone = { it >= gone }, gravity = { if (it < out) inHolder else inPocket },
    ) { if (it <= 100) 5f else 0f }

    @Test fun `leaving a car that is switched off ends the drive soon`() {
        assertEquals(listOf(120 to OVER), leave(gone = 100, out = 105))
        assertEquals("parked first, then switched off", listOf(160 to OVER), leave(gone = 140, out = 145))
        assertEquals("sat in it for a while", listOf(210 to OVER), leave(gone = 110, out = 200).map { (s, c) -> (s + 1) / 10 * 10 to c })
        assertEquals("while waiting", listOf(400 to WAITING, 920 to OVER), leave(gone = 900, out = 905))
    }

    /** In a closed road the engine is off, and with it the radio: the phone in its holder still sees the street. */
    @Test fun `a car switched off in a jam ends nothing`() {
        val sits = { _: Int -> inHolder }
        assertEquals(NOTHING, courses(390, gone = { it >= 100 }, gravity = sits) { if (it <= 100) 5f else 0f })
        assertEquals("the traffic moves off again", listOf(400 to WAITING, 1000 to DRIVING), courses(1300, gone = { it >= 100 }, gravity = sits) { if (it <= 100 || it >= 1000) 5f else 0f })
        assertEquals("nobody comes back", listOf(400 to WAITING, 2800 to OVER), courses(5000, gone = { it >= 100 }, gravity = sits) { if (it <= 100) 5f else 0f })
        assertEquals("a passenger holds it", NOTHING, courses(390, gone = { it >= 100 }, gravity = { if (it < 120) inHolder else inPocket }) { if (it <= 100) 5f else 0f })
        assertEquals("without a sensor nobody knows where it is", NOTHING, courses(390, shaking = { null }, gone = { it >= 100 }) { if (it <= 100) 5f else 0f })
    }

    @Test fun `only who left the car needs no word about the end`() {
        fun ends(gone: Boolean): Boolean {
            val w = ParkedWatch()
            var i = 0
            while (w.update(1000.0 + i, if (i <= 100) 5f else 0f, if (i in 105..164) 2.5f else 0f, false, gone && i > 100, if (i < 105) inHolder else inPocket) != OVER) i++
            return w.leftCar
        }
        assertEquals(true, ends(gone = true))
        assertEquals("the radio is still on", false, ends(gone = false))
    }

    @Test fun `a lost connection while driving is no reason to stop`() {
        assertEquals(NOTHING, courses(1000, gone = { it >= 100 }) { 20f })
        assertEquals("connection came back", NOTHING, courses(300, gone = { it in 100..110 }, shaking = { if (it < 120) 0f else 2.5f }, gravity = { if (it < 120) inHolder else inPocket }) { if (it < 100) 20f else 0f })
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
