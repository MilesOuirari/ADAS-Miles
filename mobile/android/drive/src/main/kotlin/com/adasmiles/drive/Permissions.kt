package com.adasmiles.drive

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.annotation.StringRes
import androidx.core.content.ContextCompat

/** What the app may ask for, with the reason to show before the system's own question. */
enum class Permission(@param:StringRes val title: Int, @param:StringRes val reason: Int, internal val names: List<String>, internal val since: Int = 26) {
    CAMERA(R.string.permission_camera, R.string.permission_camera_reason, listOf(Manifest.permission.CAMERA)),
    LOCATION(
        R.string.permission_location, R.string.permission_location_reason,
        listOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION),
    ),
    NOTIFICATIONS(R.string.permission_notifications, R.string.permission_notifications_reason, listOf(Manifest.permission.POST_NOTIFICATIONS), 33),
    /** Only when the driver chooses his car's Bluetooth or links a second phone. */
    BLUETOOTH(R.string.permission_bluetooth, R.string.permission_bluetooth_reason, listOf(Manifest.permission.BLUETOOTH_CONNECT), 31),
}

/** State of the permissions. The screen asks with `RequestMultiplePermissions` and [toAsk]. */
class Permissions internal constructor(private val context: Context) {
    /** Location counts only as granted when it is exact: the rough one carries no speed. */
    fun granted(p: Permission) = Build.VERSION.SDK_INT < p.since ||
        ContextCompat.checkSelfPermission(context, p.names.first()) == PackageManager.PERMISSION_GRANTED

    /** Names for the system's question; empty if there is nothing to ask. */
    fun toAsk(p: Permission): Array<String> = if (granted(p)) emptyArray() else p.names.toTypedArray()
}
