package com.adasmiles.drive

import android.annotation.SuppressLint
import android.app.Notification
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import androidx.core.app.NotificationChannelCompat
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat

/** Every notification of the app. */
internal class Notifications(private val context: Context) {
    enum class Drive { RUNNING, RECORDING, NO_CAMERA, NO_WARNINGS, BLIND, TOO_HOT, WAITING, SAVING }

    private val manager = NotificationManagerCompat.from(context)
    val allowed get() = manager.areNotificationsEnabled()

    init {
        manager.createNotificationChannelsCompat(listOf(
            // Low: always there, never a sound. Warnings have their own.
            channel(DRIVE, NotificationManagerCompat.IMPORTANCE_LOW, R.string.drive_channel, R.string.drive_channel_about),
            // High: appears on the screen while the driver is just getting in.
            channel(CAR, NotificationManagerCompat.IMPORTANCE_HIGH, R.string.car_channel, R.string.car_channel_about),
        ))
    }

    private fun channel(id: String, importance: Int, name: Int, about: Int) = NotificationChannelCompat.Builder(id, importance)
        .setName(context.getString(name)).setDescription(context.getString(about)).setShowBadge(false).build()

    fun drive(what: Drive): Notification {
        val (title, text) = when (what) {
            Drive.RUNNING -> R.string.drive_running to R.string.drive_running_text
            Drive.RECORDING -> R.string.drive_recording to R.string.drive_recording_text
            Drive.NO_CAMERA -> R.string.drive_running to R.string.drive_no_camera_text
            Drive.NO_WARNINGS -> R.string.drive_running to R.string.drive_no_warnings_text
            Drive.BLIND -> R.string.drive_running to R.string.drive_blind_text
            Drive.TOO_HOT -> R.string.drive_hot to R.string.drive_hot_text
            Drive.WAITING -> R.string.drive_waiting to R.string.drive_waiting_text
            Drive.SAVING -> R.string.drive_saving to R.string.drive_saving_text
        }
        return base(DRIVE, title, context.getString(text)).setOngoing(true).setOnlyAlertOnce(true)
            .setCategory(NotificationCompat.CATEGORY_NAVIGATION)
            // Otherwise Android 12+ may hide it for ten seconds.
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .apply { if (what != Drive.SAVING) addAction(0, context.getString(R.string.drive_stop), stop()) }
            .build()
    }

    @SuppressLint("MissingPermission")
    fun update(what: Drive) { if (allowed) manager.notify(DRIVE_ID, drive(what)) }

    fun showCarConnected(name: String?) = offer(
        if (name.isNullOrBlank()) context.getString(R.string.car_connected) else context.getString(R.string.car_connected_name, name), R.string.car_connected_text, CAR_VISIBLE_MS,
    )

    /** Nobody ended the drive: in a long traffic jam the driver has to know that the warnings are off. */
    fun showEnded() = offer(context.getString(R.string.drive_ended), R.string.drive_ended_text, ENDED_VISIBLE_MS)

    /** The app has crashed and could not go on by itself. */
    fun showWarningsOff() = offer(context.getString(R.string.drive_broken), R.string.drive_broken_text, ENDED_VISIBLE_MS)

    /** The app has crashed and goes on: whoever had it on the screen sees that it is gone. */
    @SuppressLint("MissingPermission")
    fun showBack() {
        if (allowed) manager.notify(OFFER_ID, base(CAR, R.string.drive_back, context.getString(R.string.drive_back_text)).setAutoCancel(true)
            .setPriority(NotificationCompat.PRIORITY_HIGH).setTimeoutAfter(BACK_VISIBLE_MS).build())
    }

    /** Something that starts a drive with a tap. */
    @SuppressLint("MissingPermission")
    private fun offer(title: String, text: Int, visibleMs: Long) {
        if (allowed) manager.notify(OFFER_ID, base(CAR, 0, context.getString(text)).setContentTitle(title)
            .setContentIntent(open(START_REQUEST, startDrive = true)).setAutoCancel(true)
            .setPriority(NotificationCompat.PRIORITY_HIGH).setTimeoutAfter(visibleMs).build())
    }

    fun hideOffer() = manager.cancel(OFFER_ID)

    @SuppressLint("MissingPermission")
    fun showIncidentSaved() {
        if (allowed) manager.notify(INCIDENT_ID, base(DRIVE, R.string.incident_saved, context.getString(R.string.incident_saved_text)).setAutoCancel(true).build())
    }

    private fun base(channel: String, title: Int, text: String) = NotificationCompat.Builder(context, channel)
        .setSmallIcon(R.drawable.ic_drive).setContentText(text).setStyle(NotificationCompat.BigTextStyle().bigText(text))
        .setVisibility(NotificationCompat.VISIBILITY_PUBLIC).setContentIntent(open(OPEN_REQUEST, startDrive = false))
        .apply { if (title != 0) setContentTitle(context.getString(title)) }

    private fun open(request: Int, startDrive: Boolean): PendingIntent? {
        val intent = context.packageManager.getLaunchIntentForPackage(context.packageName) ?: return null
        if (startDrive) intent.putExtra(EXTRA_START, true)
        return PendingIntent.getActivity(context, request, intent, PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE)
    }

    private fun stop() = PendingIntent.getService(
        context, STOP_REQUEST, Intent(context, DriveService::class.java).setAction(DriveService.STOP), PendingIntent.FLAG_IMMUTABLE,
    )

    companion object {
        const val DRIVE_ID = 1
        const val OFFER_ID = 2
        private const val INCIDENT_ID = 3
        private const val DRIVE = "drive"
        private const val CAR = "car"
        private const val OPEN_REQUEST = 1
        private const val START_REQUEST = 2
        private const val STOP_REQUEST = 3
        private const val CAR_VISIBLE_MS = 10 * 60_000L
        private const val ENDED_VISIBLE_MS = 2 * 3600_000L
        private const val BACK_VISIBLE_MS = 60_000L
        private const val EXTRA_START = "com.adasmiles.drive.START"

        /** True once if the driver tapped "start the drive"; a recreated screen must not start again. */
        fun takeStart(intent: Intent?): Boolean {
            if (intent?.getBooleanExtra(EXTRA_START, false) != true) return false
            intent.removeExtra(EXTRA_START)
            return intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY == 0
        }
    }
}
