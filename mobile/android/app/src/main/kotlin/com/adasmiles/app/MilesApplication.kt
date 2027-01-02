package com.adasmiles.app

import android.app.Application
import android.os.Build
import com.adasmiles.drive.DriveServices
import com.adasmiles.ui.UiDeps
import java.io.File

class MilesApplication : Application() {
    lateinit var services: DriveServices private set
    lateinit var system: AppSystem private set
    lateinit var deps: UiDeps private set

    override fun onCreate() {
        super.onCreate()
        // The processes beside this one (chips, watch) need nothing of all this, and two must not open the same files.
        if (processName() != packageName) return
        val s = DriveServices.get(this)
        services = s
        system = AppSystem(this, s.permissions) { s.bluetooth.paired() }
        deps = UiDeps(
            s.controller, s.trips, s.cars, s.settings, s.pro, s.navigation, AppViews(s), system, s.accidents,
            IncidentVideos(s.incidents), BuildConfig.VERSION_NAME, getString(R.string.provider).trim(), secondPhone = s.secondPhone, chips = s.chips,
            offRoad = s.offRoad,
        )
    }
    private fun processName(): String =
        if (Build.VERSION.SDK_INT >= 28) getProcessName() else File("/proc/self/cmdline").readText().substringBefore('\u0000')
}
