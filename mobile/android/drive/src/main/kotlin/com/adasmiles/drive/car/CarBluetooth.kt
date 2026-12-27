package com.adasmiles.drive.car

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothClass
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.content.ContextCompat
import kotlinx.coroutines.flow.MutableSharedFlow

/** A paired Bluetooth device the driver can choose as his car, or as his other [phone]. */
data class CarDevice(val name: String, val address: String, val phone: Boolean = false)

/** Which car the phone is connected to. */
class CarBluetooth internal constructor(private val context: Context) {
    private val adapter get() = context.getSystemService(BluetoothManager::class.java)?.adapter

    val allowed get() = Build.VERSION.SDK_INT < 31 ||
        ContextCompat.checkSelfPermission(context, Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED

    /** Paired devices by name; empty without permission or with Bluetooth off. */
    @SuppressLint("MissingPermission")
    fun paired(): List<CarDevice> = if (!allowed) emptyList() else try {
        adapter?.bondedDevices.orEmpty().map { CarDevice(it.name ?: it.address, it.address, it.bluetoothClass?.majorDeviceClass == BluetoothClass.Device.Major.PHONE) }.sortedBy { it.name.lowercase() }
    } catch (_: SecurityException) { emptyList() }

    internal companion object {
        /** Connects and disconnects of the chosen car while the app is running. */
        val changes = MutableSharedFlow<CarEvent>(extraBufferCapacity = 8)
    }
}

internal data class CarEvent(val address: String, val name: String?, val connected: Boolean)

/** The event in a system broadcast, or null if it is something else. */
@SuppressLint("MissingPermission")
internal fun carEvent(intent: Intent): CarEvent? {
    val connected = when (intent.action) {
        BluetoothDevice.ACTION_ACL_CONNECTED -> true
        BluetoothDevice.ACTION_ACL_DISCONNECTED -> false
        else -> return null
    }
    val device = if (Build.VERSION.SDK_INT >= 33) intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
    else @Suppress("DEPRECATION") intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE)
    device ?: return null
    return CarEvent(device.address, try { device.name } catch (_: SecurityException) { null }, connected)
}
