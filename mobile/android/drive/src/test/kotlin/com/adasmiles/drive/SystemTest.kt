package com.adasmiles.drive

import android.Manifest
import android.app.Activity
import android.app.Application
import android.app.Notification
import android.app.NotificationManager
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.content.ComponentName
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.location.Address
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.Problem
import com.adasmiles.drive.billing.ProStore
import com.adasmiles.drive.car.CarEvent
import com.adasmiles.drive.car.CarLinkReceiver
import com.adasmiles.drive.car.carEvent
import com.adasmiles.drive.route.MapNavigation
import com.adasmiles.drive.storage.SystemPlaces
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import java.util.Locale

@RunWith(AndroidJUnit4::class)
class SystemTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val manager get() = shadowOf(app.getSystemService(NotificationManager::class.java))

    /** Every test has a new app, but the services are kept in a static field. */
    @Before fun freshServices() = DriveServices::class.java.getDeclaredField("instance").apply { isAccessible = true }.set(null, null)

    @Before fun aLauncherActivity() {
        val main = ComponentName(app, "com.adasmiles.Main")
        shadowOf(app.packageManager).addActivityIfNotPresent(main)
        shadowOf(app.packageManager).addIntentFilterForActivity(main, IntentFilter(Intent.ACTION_MAIN).apply { addCategory(Intent.CATEGORY_LAUNCHER) })
        shadowOf(app).grantPermissions(Manifest.permission.POST_NOTIFICATIONS, Manifest.permission.BLUETOOTH_CONNECT)
    }

    private fun Notification.text(key: String) = extras.getCharSequence(key).toString()

    // Notifications

    @Test fun `the notification of a drive can end it and opens the app`() {
        val n = Notifications(app).drive(Notifications.Drive.RUNNING)
        assertEquals("Drive in progress", n.text(Notification.EXTRA_TITLE))
        assertTrue(n.flags and Notification.FLAG_ONGOING_EVENT != 0)
        val stop = shadowOf(n.actions.single().actionIntent)
        assertTrue(n.actions.single().actionIntent.isService)
        assertEquals(DriveService.STOP, stop.savedIntent.action)
        assertTrue(n.contentIntent.isActivity)
        assertFalse("opening the app is not starting a drive", Notifications.takeStart(shadowOf(n.contentIntent).savedIntent))
        assertNull("nothing to end any more", Notifications(app).drive(Notifications.Drive.SAVING).actions)
    }

    @Test fun `a tap goes on with a drive that ended by itself`() {
        Notifications(app).showEnded()
        val n = manager.getNotification(Notifications.OFFER_ID)
        assertEquals("Drive ended", n.text(Notification.EXTRA_TITLE))
        assertTrue(Notifications.takeStart(Intent(shadowOf(n.contentIntent).savedIntent)))
    }

    @Config(qualifiers = "de")
    @Test fun `texts are German on a German phone`() {
        assertEquals("Fahrt läuft", Notifications(app).drive(Notifications.Drive.RUNNING).text(Notification.EXTRA_TITLE))
    }

    @Config(sdk = [32])
    @Test fun `notifications need no permission before Android 13`() {
        shadowOf(app).denyPermissions(Manifest.permission.POST_NOTIFICATIONS)
        assertTrue(Notifications(app).allowed)
        assertArrayEquals(emptyArray(), Permissions(app).toAsk(Permission.NOTIFICATIONS))
    }

    @Test fun `without permission nothing is shown`() {
        shadowOf(app).denyPermissions(Manifest.permission.POST_NOTIFICATIONS)
        manager.setNotificationsEnabled(false)
        val n = Notifications(app)
        n.update(Notifications.Drive.RUNNING); n.showCarConnected("Golf"); n.showIncidentSaved()
        assertEquals(0, manager.size())
        assertArrayEquals(arrayOf(Manifest.permission.POST_NOTIFICATIONS), Permissions(app).toAsk(Permission.NOTIFICATIONS))
    }

    @Test fun `the rough location is not enough`() {
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_COARSE_LOCATION)
        assertFalse(Permissions(app).granted(Permission.LOCATION))
        shadowOf(app).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION)
        assertTrue(Permissions(app).granted(Permission.LOCATION))
    }

    // Bluetooth of the car

    private val address = "00:11:22:33:AA:BB"
    private fun broadcast(action: String) = Intent(action).putExtra(BluetoothDevice.EXTRA_DEVICE, app.getSystemService(BluetoothManager::class.java).adapter.getRemoteDevice(address))

    @Test fun `only connects and disconnects are understood`() {
        assertEquals(CarEvent(address, null, true), carEvent(broadcast(BluetoothDevice.ACTION_ACL_CONNECTED))?.copy(name = null))
        assertEquals(false, carEvent(broadcast(BluetoothDevice.ACTION_ACL_DISCONNECTED))?.connected)
        assertNull(carEvent(broadcast(BluetoothDevice.ACTION_FOUND)))
        assertNull(carEvent(Intent(BluetoothDevice.ACTION_ACL_CONNECTED)))
    }

    @Test fun `only the chosen car offers a drive, and a tap starts it once`() = runBlocking {
        val services = DriveServices.get(app)
        val receiver = CarLinkReceiver()
        receiver.onReceive(app, broadcast(BluetoothDevice.ACTION_ACL_CONNECTED))
        assertEquals("no car chosen", 0, manager.size())
        services.settings.update { it.copy(autoStartDevice = "00:00:00:00:00:01") }
        receiver.onReceive(app, broadcast(BluetoothDevice.ACTION_ACL_CONNECTED))
        assertEquals("another device", 0, manager.size())
        services.settings.update { it.copy(autoStartDevice = address.lowercase()) }
        receiver.onReceive(app, broadcast(BluetoothDevice.ACTION_ACL_CONNECTED))
        val n = manager.allNotifications.single()
        assertEquals("nothing starts by itself", DrivePhase.IDLE, services.controller.state.value.phase)
        assertNull(shadowOf(app).nextStartedService)
        val intent = Intent(shadowOf(n.contentIntent).savedIntent)
        assertTrue(services.startedByCar(intent))
        assertFalse("not again after turning the phone", services.startedByCar(intent))
        assertFalse(services.startedByCar(null))
        val old = Intent(shadowOf(n.contentIntent).savedIntent).addFlags(Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY)
        assertFalse("not from the list of recent apps", services.startedByCar(old))
        receiver.onReceive(app, broadcast(BluetoothDevice.ACTION_ACL_DISCONNECTED))
        assertEquals("gone with the car", 0, manager.size())
    }

    @Test fun `the receiver sleeps until a car is chosen`() {
        val name = ComponentName(app, CarLinkReceiver::class.java)
        val info = app.packageManager.getReceiverInfo(name, PackageManager.MATCH_DISABLED_COMPONENTS)
        assertFalse(info.enabled)
        CarLinkReceiver.listen(app, true)
        assertEquals(PackageManager.COMPONENT_ENABLED_STATE_ENABLED, app.packageManager.getComponentEnabledSetting(name))
        CarLinkReceiver.listen(app, false)
        assertEquals(PackageManager.COMPONENT_ENABLED_STATE_DEFAULT, app.packageManager.getComponentEnabledSetting(name))
    }

    // Routes

    private fun install(name: String, scheme: String) {
        val map = ComponentName(name, "$name.Map")
        shadowOf(app.packageManager).addActivityIfNotPresent(map)
        shadowOf(app.packageManager).addIntentFilterForActivity(map, IntentFilter(Intent.ACTION_VIEW).apply { addCategory(Intent.CATEGORY_DEFAULT); addDataScheme(scheme) })
    }

    @Test fun `Google Maps starts its navigation directly`() {
        assertTrue(MapNavigation(app).navigateTo(" Marienplatz 1, München & Umgebung "))
        val i = shadowOf(app).nextStartedActivity
        assertEquals("com.google.android.apps.maps", i.`package`)
        assertEquals("google.navigation:q=Marienplatz%201%2C%20M%C3%BCnchen%20%26%20Umgebung&mode=d", i.dataString)
    }

    @Test fun `without Google Maps the driver chooses another app`() {
        shadowOf(app).checkActivities(true)
        shadowOf(app.packageManager).addActivityIfNotPresent(ComponentName("android", "com.android.internal.app.ChooserActivity"))
        shadowOf(app.packageManager).addIntentFilterForActivity(ComponentName("android", "com.android.internal.app.ChooserActivity"),
            IntentFilter(Intent.ACTION_CHOOSER).apply { addCategory(Intent.CATEGORY_DEFAULT) })
        assertFalse("no map app at all", MapNavigation(app).navigateTo("Ulm"))
        install("org.maps", "geo")
        assertTrue(MapNavigation(app).navigateTo("Ulm"))
        assertEquals(Intent.ACTION_CHOOSER, shadowOf(app).nextStartedActivity.action)
        assertFalse("empty", MapNavigation(app).navigateTo("  "))
    }

    // Addresses

    @Test fun `an address is as long as it is known`() {
        fun address(change: Address.() -> Unit) = SystemPlaces.format(Address(Locale.GERMANY).apply(change))
        assertEquals("Hauptstr. 5, 80331 München", address { thoroughfare = "Hauptstr."; subThoroughfare = "5"; postalCode = "80331"; locality = "München" })
        assertEquals("80331 München", address { subThoroughfare = "5"; postalCode = "80331"; locality = "München" })
        assertEquals("A 8", address { thoroughfare = "A 8" })
        assertEquals("Somewhere", address { setAddressLine(0, "Somewhere") })
        assertNull(address {})
    }

    // The whole

    @Test fun `an answered permission question is noticed at once`() {
        val s = DriveServices.get(app)
        val screen = Robolectric.buildActivity(Activity::class.java).setup()
        assertTrue(Problem.NO_CAMERA_PERMISSION in s.controller.state.value.problems)
        // The question covers the screen without hiding it.
        screen.pause()
        shadowOf(app).grantPermissions(Manifest.permission.CAMERA)
        screen.resume()
        assertFalse(Problem.NO_CAMERA_PERMISSION in s.controller.state.value.problems)
    }

    @Test fun `everything the app needs is there once`() {
        val s = DriveServices.get(app)
        assertSame(s, DriveServices.get(app))
        assertNotNull(s.trips); assertNotNull(s.cars); assertNotNull(s.navigation); assertNotNull(s.bluetooth.paired())
        assertTrue(s.pro is ProStore)
        assertNull(s.scene.value)
        assertEquals(DrivePhase.IDLE, s.controller.state.value.phase)
    }
}
