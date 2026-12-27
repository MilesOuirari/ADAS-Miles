package com.adasmiles.drive.link

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothServerSocket
import android.bluetooth.BluetoothSocket
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import androidx.core.content.ContextCompat
import com.adasmiles.drive.Permission
import com.adasmiles.drive.Permissions
import java.io.IOException
import java.util.UUID
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * Classic Bluetooth between two paired phones, in the variant that checks the pairing and encrypts. The app never
 * searches for devices and never makes itself visible.
 */
@SuppressLint("MissingPermission") // [ready] is false without it, and a permission taken away later ends as IOException.
internal class BluetoothRadio(private val context: Context, private val permissions: Permissions) : Radio {
    private val adapter: BluetoothAdapter? get() = context.getSystemService(BluetoothManager::class.java)?.adapter
    private val readyFlow = MutableStateFlow(read())
    override val ready: StateFlow<Boolean> get() = readyFlow

    init {
        val switched = object : BroadcastReceiver() {
            override fun onReceive(c: Context, intent: Intent) = refresh()
        }
        // Exported, because Android's Bluetooth runs as a user of its own. No other app may send this broadcast.
        ContextCompat.registerReceiver(context, switched, IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED), ContextCompat.RECEIVER_EXPORTED)
    }

    /** Android does not tell when a permission changes. */
    fun refresh() { readyFlow.value = read() }

    private fun read() = permissions.granted(Permission.BLUETOOTH) && adapter?.isEnabled == true

    override fun door(): Door = orGone { SocketDoor(present().listenUsingRfcommWithServiceRecord(SERVICE, ID)) }

    override fun line(address: String): Line = orGone { SocketLine(present().getRemoteDevice(address).createRfcommSocketToServiceRecord(ID)) }

    private fun present() = adapter ?: throw IOException("no Bluetooth")

    private class SocketDoor(private val socket: BluetoothServerSocket) : Door {
        override fun accept(): Line = orGone { SocketLine(socket.accept()) }
        override fun close() = quietly(socket::close)
    }

    private class SocketLine(private val socket: BluetoothSocket) : Line {
        override val input get() = socket.inputStream
        override val output get() = socket.outputStream
        override val name get() = try { socket.remoteDevice.name.orEmpty() } catch (_: SecurityException) { "" }
        override fun open() = orGone { socket.connect() }
        override fun close() = quietly(socket::close)
    }

    private companion object {
        const val SERVICE = "Head-up display"
        /** Known to both phones; a receiver finds the sender with it. */
        val ID: UUID = UUID.fromString("4d4e9e5d-c266-4846-945b-e1e59cf4a9f4")

        inline fun <T> orGone(call: () -> T): T = try { call() } catch (e: SecurityException) { throw IOException(e) } catch (e: IllegalArgumentException) { throw IOException(e) }
        /** Some versions of Android stumble over sockets that are already gone. Nothing depends on it. */
        inline fun quietly(close: () -> Unit) = try { close() } catch (_: IOException) { } catch (_: RuntimeException) { }
    }
}
