package com.adasmiles.drive

import android.app.ForegroundServiceStartNotAllowedException
import android.app.Notification
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.util.Log
import androidx.core.app.ServiceCompat
import androidx.lifecycle.LifecycleService
import com.adasmiles.contracts.DrivePhase

/**
 * Keeps the drive alive while another app is in front, in picture-in-picture or with the screen
 * off. Everything else happens in [DriveControl]; the camera is bound to the life of this service.
 *
 * After a crash Android starts it again without an order, and the drive goes on: see [com.adasmiles.drive.comeback.Comeback].
 * The trip up to then is recovered at the same time.
 */
class DriveService : LifecycleService() {
    private val control get() = DriveServices.get(this).control
    @Volatile private var latestStart = -1

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        super.onStartCommand(intent, flags, startId)
        latestStart = startId
        when (intent?.action) {
            START -> if (goForeground(Notifications(this).drive(Notifications.Drive.RUNNING))) control.serviceReady(this) else {
                control.serviceRefused()
                stopSelf(startId)
            }
            // Without a drive only if the app was killed and its notification was still there.
            STOP -> if (control.state.value.phase == DrivePhase.IDLE) stopSelf(startId) else control.stop()
            null -> comeBack(startId)
            else -> stopSelf(startId)
        }
        return START_STICKY
    }

    private fun comeBack(startId: Int) {
        // The driver was quicker and has begun a new drive himself.
        if (control.state.value.phase != DrivePhase.IDLE) return
        val notifications = Notifications(this)
        when {
            !control.wasCutOff() -> stopSelf(startId)
            goForeground(notifications.drive(Notifications.Drive.RUNNING)) -> control.comeBack(this)
            else -> { notifications.showWarningsOff(); stopSelf(startId) }
        }
    }

    /** Also called again when a permission was granted during the drive. */
    internal fun goForeground(notification: Notification): Boolean {
        val permissions = Permissions(this)
        val types = serviceTypes(Build.VERSION.SDK_INT, permissions.granted(Permission.CAMERA), permissions.granted(Permission.LOCATION))
            ?: return false
        return try {
            ServiceCompat.startForeground(this, Notifications.DRIVE_ID, notification, types)
            true
        } catch (e: SecurityException) {
            // Android 14+: permission taken back or app no longer visible.
            Log.e("miles", "service: ${e.message}")
            false
        } catch (e: IllegalStateException) {
            if (Build.VERSION.SDK_INT >= 31 && e !is ForegroundServiceStartNotAllowedException) throw e
            Log.e("miles", "service: ${e.message}")
            false
        }
    }

    /** Has no effect on a start that is already on its way: then the service goes on with the new drive. */
    internal fun finish() {
        ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
        stopSelf(latestStart)
    }

    override fun onDestroy() {
        // Before super: the camera closes with the lifecycle.
        control.serviceGone(this)
        super.onDestroy()
    }

    companion object {
        internal const val START = "com.adasmiles.drive.action.START"
        internal const val STOP = "com.adasmiles.drive.action.STOP"

        /** False if Android refuses because the app is not visible. */
        internal fun start(context: Context): Boolean = try {
            // Not startForegroundService(): the app is visible here, and that call would crash
            // the app if the system then refuses the camera.
            context.startService(Intent(context, DriveService::class.java).setAction(START)) != null
        } catch (e: IllegalStateException) {
            Log.e("miles", "service: ${e.message}")
            false
        }

        /** Types a running service declares; null = nothing it may do. */
        internal fun serviceTypes(sdk: Int, camera: Boolean, location: Boolean): Int? {
            if (!camera && !location) return null
            var types = 0
            if (location) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION
            // Android 10 does not know the camera type yet and allows the camera without it.
            if (camera && sdk >= 30) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
            return types
        }
    }
}
