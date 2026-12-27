package com.adasmiles.app

import android.app.Application
import android.content.pm.PackageManager
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** What the libraries add to the app without being asked. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], application = Application::class)
class PackageTest {
    private val app: Application = ApplicationProvider.getApplicationContext()

    @Test fun `no library reports to its maker`() {
        val all = app.packageManager.getPackageInfo(app.packageName, PackageManager.GET_PERMISSIONS or PackageManager.GET_PROVIDERS)
        assertEquals("the way out", emptyList<String>(), all.requestedPermissions!!.filter { it == "android.permission.INTERNET" })
        assertEquals("statistics that begin before the app", emptyList<String>(), all.providers!!.map { it.name }.filter { "elemetry" in it })
    }
}
