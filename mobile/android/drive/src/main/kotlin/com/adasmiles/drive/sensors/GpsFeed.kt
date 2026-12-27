package com.adasmiles.drive.sensors

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.ApplicationInfo
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.location.LocationRequest
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import androidx.core.content.ContextCompat
import androidx.core.content.PermissionChecker.PERMISSION_GRANTED
import androidx.core.location.LocationManagerCompat
import java.util.concurrent.Executor

/** Positions once per second from the phone's own location service, without Google Play services. */
internal class GpsFeed(private val context: Context, private val onFix: (Fix) -> Unit) : LocationListener {
    private val manager = context.getSystemService(LocationManager::class.java)
    private val filter = FixFilter(allowMock = context.applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE != 0)
    private var thread: HandlerThread? = null

    val switchedOn get() = LocationManagerCompat.isLocationEnabled(manager)

    /** False without permission. Providers may be switched off now and on later: they stay registered. */
    @SuppressLint("MissingPermission")
    fun start(): Boolean {
        if (ContextCompat.checkSelfPermission(context, Manifest.permission.ACCESS_FINE_LOCATION) != PERMISSION_GRANTED) return false
        if (thread != null) return true
        val t = HandlerThread("miles-gps").also { it.start(); thread = it }
        val providers = buildList {
            add(LocationManager.GPS_PROVIDER)
            if (Build.VERSION.SDK_INT >= 31) add(LocationManager.FUSED_PROVIDER)
        }
        val known = manager.allProviders
        for (p in providers) if (p in known) {
            if (Build.VERSION.SDK_INT >= 31) {
                val request = LocationRequest.Builder(INTERVAL_MS).setQuality(LocationRequest.QUALITY_HIGH_ACCURACY)
                    .setMinUpdateIntervalMillis(INTERVAL_MS / 2).build()
                manager.requestLocationUpdates(p, request, Executor(Handler(t.looper)::post), this)
            } else manager.requestLocationUpdates(p, INTERVAL_MS, 0f, this, t.looper)
        }
        return true
    }

    fun stop() {
        manager.removeUpdates(this)
        thread?.quitSafely()
        thread = null
    }

    override fun onLocationChanged(l: Location) {
        filter.accept(l.raw(), SystemClock.elapsedRealtimeNanos())?.let(onFix)
    }

    // Android 8 to 10 call these although they are optional today.
    override fun onProviderEnabled(provider: String) = Unit
    override fun onProviderDisabled(provider: String) = Unit
    @Deprecated("Only called by Android 9 and older")
    override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) = Unit

    private companion object { const val INTERVAL_MS = 1000L }
}

internal fun Location.raw() = RawFix(
    elapsedRealtimeNanos, latitude, longitude,
    altitude.takeIf { hasAltitude() }, speed.takeIf { hasSpeed() }, bearing.takeIf { hasBearing() },
    accuracy.takeIf { hasAccuracy() },
    speedAccuracyMetersPerSecond.takeIf { hasSpeedAccuracy() },
    bearingAccuracyDegrees.takeIf { hasBearingAccuracy() },
    satellite = provider == LocationManager.GPS_PROVIDER,
    @Suppress("DEPRECATION") if (Build.VERSION.SDK_INT >= 31) isMock else isFromMockProvider,
)
