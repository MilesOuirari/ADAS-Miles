package com.adasmiles.app

import android.Manifest
import android.app.Application
import android.content.Intent
import android.net.Uri
import android.view.WindowManager
import androidx.test.core.app.ApplicationProvider
import com.adasmiles.drive.DriveServices
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.SystemPage
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.shadows.ShadowSystemClock
import java.time.Duration

/** Without the start of the app itself: the native library does not exist on the desktop. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], application = Application::class)
class AppSystemTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val camera = Manifest.permission.CAMERA
    private lateinit var activity: MainActivity
    private lateinit var system: AppSystem

    @Before fun start() {
        // Created, but onCreate() is not run: only its window and the memory of Android for permissions are used.
        activity = Robolectric.buildActivity(MainActivity::class.java).get()
        system = AppSystem(app, DriveServices.get(app).permissions) { emptyList() }.apply { attach(activity) }
    }

    private fun recommendExplanation(on: Boolean) = shadowOf(app.packageManager).setShouldShowRequestPermissionRationale(camera, on)
    private val grant get() = system.grants.value[AppPermission.CAMERA]

    @Test fun `never asked, refused once, refused for good, allowed in the settings`() {
        assertEquals(Grant.ASKABLE, grant)
        recommendExplanation(true)
        system.refresh()
        assertEquals(Grant.ASKABLE, grant)
        recommendExplanation(false)
        system.refresh()
        assertEquals(Grant.BLOCKED, grant)
        shadowOf(app).grantPermissions(camera)
        system.refresh()
        assertEquals(Grant.GRANTED, grant)
        // Taken away again, for example because the app was not used for months: a new question is allowed.
        shadowOf(app).denyPermissions(camera)
        system.refresh()
        assertEquals(Grant.ASKABLE, grant)
    }

    @Test fun `a question closed without an answer may be asked again, one the system never showed may not`() {
        fun ask(millis: Long) {
            try { system.request(AppPermission.CAMERA) } catch (_: IllegalStateException) { /* the launcher is not registered here */ }
            ShadowSystemClock.advanceBy(Duration.ofMillis(millis))
            system.answered()
        }
        ask(2000)
        assertEquals(Grant.ASKABLE, grant)
        ask(20)
        assertEquals(Grant.BLOCKED, grant)
    }

    @Test @Config(sdk = [30]) fun `what this Android does not know counts as granted`() {
        assertEquals(Grant.GRANTED, system.grants.value[AppPermission.NOTIFICATIONS])
        assertEquals(Grant.GRANTED, system.grants.value[AppPermission.BLUETOOTH])
    }

    @Test fun `pages of the system`() {
        val seen = SystemPage.entries.map { system.open(it); shadowOf(app).nextStartedActivity }
        assertEquals(
            listOf("android.settings.APPLICATION_DETAILS_SETTINGS", "android.settings.LOCATION_SOURCE_SETTINGS", "android.settings.APP_NOTIFICATION_SETTINGS", Intent.ACTION_VIEW, "android.settings.BLUETOOTH_SETTINGS"),
            seen.map { it.action },
        )
        assertEquals("package:${app.packageName}", seen[0].dataString)
    }

    @Suppress("DEPRECATION")
    @Test fun `a shared text arrives as a readable file with a harmless name`() {
        system.shareText("Fahrten/../2026.csv", "text/csv", "a;b\n1;2\n")
        val sheet = shadowOf(app).nextStartedActivity
        assertEquals(Intent.ACTION_CHOOSER, sheet.action)
        val send = sheet.getParcelableExtra<Intent>(Intent.EXTRA_INTENT)!!
        val address = send.getParcelableExtra<Uri>(Intent.EXTRA_STREAM)!!
        assertEquals("content", address.scheme)
        assertEquals("text/csv", send.type)
        assertTrue(send.flags and Intent.FLAG_GRANT_READ_URI_PERMISSION != 0)
        assertEquals("a;b\n1;2\n", app.contentResolver.openInputStream(address)!!.reader().readText())
        assertFalse(address.path!!.substringAfterLast('/').contains('/'))
    }

    @Test fun `brightness and the lit screen belong to the window and are given back`() {
        system.setBrightness(0f)
        // 0 would switch some displays off.
        assertEquals(0.01f, activity.window.attributes.screenBrightness)
        system.setBrightness(null)
        assertEquals(WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE, activity.window.attributes.screenBrightness)
        system.keepScreenOn(true)
        assertTrue(activity.window.attributes.flags and WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON != 0)
        system.keepScreenOn(false)
        assertFalse(activity.window.attributes.flags and WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON != 0)
    }

    @Test fun `the phone app opens with the number and does not call`() {
        assertTrue(system.dial("0800 250 260 0"))
        val asked = shadowOf(app).nextStartedActivity
        assertEquals(Intent.ACTION_DIAL, asked.action)
        assertEquals("tel:08002502600", asked.dataString)
        shadowOf(app).checkActivities(true)
        assertFalse("a tablet without a phone app", system.dial("112"))
    }

    @Test fun `without an activity nothing breaks`() {
        system.detach(activity)
        system.setBrightness(1f)
        system.keepScreenOn(true)
        system.request(AppPermission.CAMERA)
        assertFalse(system.enterPictureInPicture())
    }
}
