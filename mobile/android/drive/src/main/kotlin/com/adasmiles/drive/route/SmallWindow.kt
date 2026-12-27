package com.adasmiles.drive.route

import android.app.Activity
import android.app.PictureInPictureParams
import android.content.pm.PackageManager
import android.graphics.Rect
import android.os.Build
import android.util.Rational

/**
 * Picture-in-picture: our display goes on in a small window above the map app.
 * The activity needs android:supportsPictureInPicture="true" and must handle size changes itself.
 */
object SmallWindow {
    fun available(activity: Activity) = activity.packageManager.hasSystemFeature(PackageManager.FEATURE_PICTURE_IN_PICTURE)

    /**
     * Call when a drive starts or ends and when the layout changes. With `driving` Android 12+
     * shrinks the app by itself as soon as the driver leaves it, for example for the map app.
     * `from` = part of the screen that stays visible, for a smooth change.
     */
    fun prepare(activity: Activity, driving: Boolean, from: Rect? = null) {
        if (Build.VERSION.SDK_INT >= 31 && available(activity)) activity.setPictureInPictureParams(params(driving, from))
    }

    /** Android 8 to 11: call from Activity.onUserLeaveHint(). False if the driver has switched this off. */
    fun enter(activity: Activity, from: Rect? = null): Boolean {
        if (!available(activity) || activity.isInPictureInPictureMode) return false
        return try { activity.enterPictureInPictureMode(params(driving = true, from)) } catch (_: IllegalStateException) { false }
    }

    private fun params(driving: Boolean, from: Rect?) = PictureInPictureParams.Builder().apply {
        setAspectRatio(Rational(4, 3))
        if (from != null) setSourceRectHint(from)
        if (Build.VERSION.SDK_INT >= 31) {
            setAutoEnterEnabled(driving)
            // Drawn anew in every size, not stretched like a video.
            setSeamlessResizeEnabled(false)
        }
    }.build()
}
