package com.adasmiles.app

import android.app.Application
import com.adasmiles.drive.DriveServices
import com.adasmiles.ui.UiDeps

class MilesApplication : Application() {
    lateinit var services: DriveServices private set
    lateinit var system: AppSystem private set
    lateinit var deps: UiDeps private set

    override fun onCreate() {
        super.onCreate()
        val s = DriveServices.get(this)
        services = s
        system = AppSystem(this, s.permissions) { s.bluetooth.paired() }
        deps = UiDeps(
            s.controller, s.trips, s.cars, s.settings, s.pro, s.navigation, AppViews(s), system, s.accidents,
            IncidentVideos(s.incidents), BuildConfig.VERSION_NAME, getString(R.string.provider).trim(), secondPhone = s.secondPhone,
        )
    }
}
