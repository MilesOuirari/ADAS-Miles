package com.adasmiles.drive.storage

import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.emptyPreferences
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.ViewMode
import com.adasmiles.drive.LastDrive
import com.adasmiles.drive.PhoneMemory
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.io.IOException

@RunWith(AndroidJUnit4::class)
class SettingsStoreTest {
    private val context = ApplicationProvider.getApplicationContext<android.content.Context>()

    /** Runs `use` like one start of the app: a data store file may only be open once. */
    private fun <T> appStart(use: suspend (SettingsStore, PhoneMemory) -> T): T = runBlocking {
        val job = Job()
        val scope = CoroutineScope(Dispatchers.IO + job)
        try { use(SettingsStore(preferences(context, "settings", scope)), PhoneMemory(preferences(context, "phone", scope))) } finally { job.cancelAndJoin() }
    }

    @Test fun `first start has the documented defaults`() {
        assertEquals(Settings(), appStart { s, _ -> s.settings.value })
        assertEquals("video only if the driver wants it", false, Settings().incidentVideo)
    }

    @Test fun `every setting survives a restart`() {
        val on = filled<Settings>(Look::class.java to Look.NIGHT, ViewMode::class.java to ViewMode.TOP)
        val all = Settings().let { d ->
            // Turn each switch away from its default.
            on.copy(sound = !d.sound, vibration = !d.vibration, warnClosingIn = !d.warnClosingIn, warnTooClose = !d.warnTooClose, warnPerson = !d.warnPerson,
                warnSpeeding = !d.warnSpeeding, warnLeadMoved = !d.warnLeadMoved, recordTrips = !d.recordTrips, savePlaces = !d.savePlaces, headUpFlipped = !d.headUpFlipped, remindBreak = !d.remindBreak, surroundings = !d.surroundings, cameraOnly = !d.cameraOnly)
        }
        assertEquals("every setting differs from its default in this test", emptyList<String>(), same(all, Settings()))
        appStart { s, _ -> s.update { all }; assertEquals("at once", all, s.settings.value) }
        assertEquals(all, appStart { s, _ -> s.settings.value })
    }

    @Test fun `no two switches are mixed up`() {
        // Every switch is on in another combination of these rounds.
        for (bit in 0 until 5) {
            val s = filled<Settings>(Look::class.java to Look.DAY, ViewMode::class.java to ViewMode.TOP) { it shr bit and 1 == 1 }
            assertEquals(s, appStart { store, _ -> store.update { s }; store.settings.value })
            assertEquals(s, appStart { store, _ -> store.settings.value })
        }
    }

    @Test fun `values out of range are corrected`() {
        val s = appStart { s, _ ->
            s.update { it.copy(volume = 7f, sensitivity = Float.NaN, speedMarginKmh = -3, keepReplayDays = -1, headUpBrightness = -1f) }
            s.settings.value
        }
        assertEquals(Settings(volume = 1f, sensitivity = 1f, speedMarginKmh = 0, keepReplayDays = 0, headUpBrightness = 0f), s)
    }

    @Test fun `a damaged file does not stop the app`() {
        appStart { s, _ -> s.update { it.copy(miles = true) } }
        File(context.noBackupFilesDir, "settings.preferences_pb").writeBytes(ByteArray(500) { (it * 37).toByte() })
        assertEquals(Settings(), appStart { s, _ -> s.settings.value })
    }

    @Test fun `a full phone does not stop the app, and the wishes count`() {
        val store = object : DataStore<Preferences> {
            var full = false
            override val data = MutableStateFlow(emptyPreferences())
            override suspend fun updateData(transform: suspend (t: Preferences) -> Preferences): Preferences {
                val new = transform(data.value)
                if (full) throw IOException("No space left on device")
                return new.also { data.value = it }
            }
        }
        fun stored() = SettingsStore(store).settings.value
        val s = SettingsStore(store)
        runBlocking {
            s.update { it.copy(volume = 0.5f) }
            store.full = true
            s.update { it.copy(view = ViewMode.TOP) }
            s.update { it.copy(miles = true) }
            assertEquals(Settings(volume = 0.5f, view = ViewMode.TOP, miles = true), s.settings.value)
            assertEquals(Settings(volume = 0.5f), stored())
            store.full = false
            s.update { it.copy(sound = false) }
        }
        assertEquals("stored as soon as there is room", Settings(volume = 0.5f, view = ViewMode.TOP, miles = true, sound = false), stored())
    }

    @Test fun `mounting of the last drive is remembered until a better one is known`() {
        val d = LastDrive(floatArrayOf(0.1f, 0.2f, -0.05f, 1.31f, 2f, 0.9f), 3, 90, 1, 66f, 2)
        appStart { _, m -> assertEquals(LastDrive(), m.read()); m.write(d) }
        assertEquals(d, appStart { _, m -> m.read() })
        // A drive without calibration, for example a short one, does not erase it.
        appStart { _, m -> m.write(LastDrive(detector = 0, latencyMs = 80f, tier = 1)) }
        val now = appStart { _, m -> m.read() }
        assertEquals(d.copy(detector = 0, latencyMs = 80f, tier = 1), now)
    }
}
