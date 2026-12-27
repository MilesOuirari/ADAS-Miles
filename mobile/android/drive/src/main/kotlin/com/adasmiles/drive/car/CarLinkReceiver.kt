package com.adasmiles.drive.car

import android.content.BroadcastReceiver
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.drive.DriveServices
import com.adasmiles.drive.Notifications

/**
 * Woken by Android when a Bluetooth device connects. Only shows a notification: a camera may not
 * be opened from the background, so the drive starts with the tap that brings the app to the front.
 */
class CarLinkReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val event = carEvent(intent) ?: return
        val services = DriveServices.get(context)
        val chosen = services.settings.settings.value.autoStartDevice
        if (chosen.isEmpty() || !event.address.equals(chosen, ignoreCase = true)) return
        CarBluetooth.changes.tryEmit(event)
        val notifications = Notifications(context)
        if (event.connected && services.controller.state.value.phase == DrivePhase.IDLE) notifications.showCarConnected(event.name)
        if (!event.connected) notifications.hideCarConnected()
    }

    companion object {
        /** Off without a chosen car: otherwise every headset would start the app. */
        internal fun listen(context: Context, on: Boolean) = context.packageManager.setComponentEnabledSetting(
            ComponentName(context, CarLinkReceiver::class.java),
            if (on) PackageManager.COMPONENT_ENABLED_STATE_ENABLED else PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
            PackageManager.DONT_KILL_APP,
        )
    }
}
