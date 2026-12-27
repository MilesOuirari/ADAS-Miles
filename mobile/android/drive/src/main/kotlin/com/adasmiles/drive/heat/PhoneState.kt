package com.adasmiles.drive.heat

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.Build
import android.os.PowerManager
import android.os.SystemClock
import androidx.core.content.ContextCompat

/** Temperature and charging. Registered only during a drive. */
internal class PhoneState(private val context: Context) {
    private val power = context.getSystemService(PowerManager::class.java)
    @Volatile private var batteryC: Float? = null
    @Volatile var charging = false
        private set
    private var headroom: Float? = null
    private var headroomAt = -1L

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context?, i: Intent?) = read(i)
    }

    fun start() {
        // System broadcast; the last one is delivered at once.
        read(ContextCompat.registerReceiver(context, receiver, IntentFilter(Intent.ACTION_BATTERY_CHANGED), ContextCompat.RECEIVER_NOT_EXPORTED))
    }

    fun stop() { runCatching { context.unregisterReceiver(receiver) } }

    private fun read(i: Intent?) {
        if (i?.action != Intent.ACTION_BATTERY_CHANGED) return
        val tenths = i.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Int.MIN_VALUE)
        // Phones without the sensor report 0.
        batteryC = if (tenths == Int.MIN_VALUE || tenths == 0) null else tenths / 10f
        charging = i.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0
    }

    fun heat(latencyMs: Float?): Heat = Heat(
        status = if (Build.VERSION.SDK_INT >= 29) power.currentThermalStatus else null,
        headroom = if (Build.VERSION.SDK_INT >= 30) forecast() else null,
        batteryC = batteryC,
        latencyMs = latencyMs,
    )

    /** The system answers only every ten seconds and NaN in between. */
    private fun forecast(): Float? {
        val now = SystemClock.elapsedRealtime()
        if (headroomAt < 0 || now - headroomAt >= FORECAST_EVERY_MS) {
            headroomAt = now
            if (Build.VERSION.SDK_INT >= 30) headroom = power.getThermalHeadroom(FORECAST_S).takeIf { it.isFinite() && it > 0 }
        }
        return headroom
    }

    private companion object {
        const val FORECAST_S = 10
        const val FORECAST_EVERY_MS = 11_000L
    }
}
