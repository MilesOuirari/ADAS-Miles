package com.adasmiles.drive.link

import android.Manifest
import android.app.Application
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothClass
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothServerSocket
import android.bluetooth.BluetoothSocket
import android.content.Intent
import android.os.Looper
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Receiving
import com.adasmiles.drive.DriveServices
import com.adasmiles.drive.Permissions
import com.adasmiles.drive.car.CarBluetooth
import java.io.IOException
import kotlin.concurrent.thread
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.shadow.api.Shadow
import org.robolectric.shadows.ShadowBluetoothServerSocket
import org.robolectric.shadows.ShadowBluetoothSocket
import org.robolectric.util.ReflectionHelpers

/** What can be checked without a second phone: permission, switch and errors of Android's Bluetooth. */
@RunWith(AndroidJUnit4::class)
class BluetoothRadioTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val adapter = app.getSystemService(BluetoothManager::class.java).adapter
    private val address = "00:11:22:33:AA:BB"
    private val device = adapter.getRemoteDevice(address)

    @Before fun build() {
        shadowOf(app).grantPermissions(Manifest.permission.BLUETOOTH_CONNECT)
        shadowOf(adapter).setEnabled(true)
        shadowOf(device).setName("Pixel")
    }

    private fun radio() = BluetoothRadio(app, Permissions(app))

    @Test fun `ready only with permission and switched on`() {
        val r = radio()
        assertTrue(r.ready.value)
        shadowOf(adapter).setEnabled(false)
        app.sendBroadcast(Intent(BluetoothAdapter.ACTION_STATE_CHANGED))
        shadowOf(Looper.getMainLooper()).idle()
        assertFalse("switched off", r.ready.value)
        shadowOf(adapter).setEnabled(true)
        app.sendBroadcast(Intent(BluetoothAdapter.ACTION_STATE_CHANGED))
        shadowOf(Looper.getMainLooper()).idle()
        assertTrue("switched on", r.ready.value)
        shadowOf(app).denyPermissions(Manifest.permission.BLUETOOTH_CONNECT)
        r.refresh()
        assertFalse("not allowed", r.ready.value)
    }

    @Test @Config(sdk = [30]) fun `before Android 12 nothing has to be asked`() {
        shadowOf(app).denyPermissions(Manifest.permission.BLUETOOTH_CONNECT)
        assertTrue(radio().ready.value)
    }

    @Test fun `the door lets a paired phone in`() {
        val door = radio().door()
        val socket = ReflectionHelpers.getField<BluetoothServerSocket>(door, "socket")
        val guest = Shadow.extract<ShadowBluetoothServerSocket>(socket).deviceConnected(device)
        val line = door.accept()
        assertEquals("Pixel", line.name)
        Shadow.extract<ShadowBluetoothSocket>(guest).inputStreamFeeder.write(7)
        assertEquals(7, line.input.read())
        door.close()
        assertThrows(IOException::class.java) { door.accept() }
    }

    @Test fun `connecting ends at once when it is not wanted any more`() {
        val line = radio().line(address)
        val socket = Shadow.extract<ShadowBluetoothSocket>(ReflectionHelpers.getField<BluetoothSocket>(line, "socket"))
        socket.blockConnect()
        socket.setConnectException(IOException("read failed, socket might closed or timeout"))
        var error: Throwable? = null
        val caller = thread { error = runCatching { line.open() }.exceptionOrNull() }
        caller.join(100)
        assertTrue("still trying", caller.isAlive)
        line.close()
        socket.unblockConnect()
        caller.join(2000)
        assertEquals("read failed, socket might closed or timeout", error?.message)
        assertThrows("no address", IOException::class.java) { radio().line("nonsense") }
    }

    @Test fun `paired phones are told apart from cars and headphones`() {
        val car = adapter.getRemoteDevice("00:11:22:33:AA:CC")
        shadowOf(car).setName("VW BT")
        shadowOf(device).setBluetoothClass(ReflectionHelpers.callConstructor(BluetoothClass::class.java, ReflectionHelpers.ClassParameter.from(Int::class.javaPrimitiveType, BluetoothClass.Device.PHONE_SMART)))
        shadowOf(adapter).setBondedDevices(setOf(device, car))
        assertEquals(listOf("Pixel" to true, "VW BT" to false), CarBluetooth(app).paired().map { it.name to it.phone })
    }

    @Test fun `the services hold one link that does nothing by itself`() {
        val link = DriveServices.get(app).secondPhone
        assertEquals(Receiving.Idle, link.receiving.value)
        assertTrue(Thread.getAllStackTraces().keys.none { it.name.startsWith("miles-link") })
    }
}
