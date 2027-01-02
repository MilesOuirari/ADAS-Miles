package com.adasmiles.drive.storage

import android.content.Context
import android.util.Log
import androidx.datastore.core.DataStore
import androidx.datastore.core.handlers.ReplaceFileCorruptionHandler
import androidx.datastore.preferences.core.MutablePreferences
import androidx.datastore.preferences.core.PreferenceDataStoreFactory
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.emptyPreferences
import androidx.datastore.preferences.core.floatPreferencesKey
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import com.adasmiles.contracts.Look
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.SettingsRepository
import com.adasmiles.contracts.ViewMode
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.io.File
import java.io.IOException

/** A damaged file becomes an empty one: default settings are better than an app that does not start. */
internal fun preferences(context: Context, name: String, scope: CoroutineScope): DataStore<Preferences> =
    PreferenceDataStoreFactory.create(ReplaceFileCorruptionHandler { emptyPreferences() }, scope = scope) {
        File(context.noBackupFilesDir, "$name.preferences_pb")
    }

internal class SettingsStore(private val store: DataStore<Preferences>) : SettingsRepository {
    // Read once while the app starts: with default values the screens would first show the welcome again.
    private val state = MutableStateFlow(runBlocking {
        try { read(store.data.first()) } catch (_: IOException) { Settings() }
    })
    override val settings: StateFlow<Settings> get() = state

    private val turn = Mutex()
    /** There was no room to store the last wishes: until there is, they are only in [state]. */
    private var unsaved = false

    /** Works without room on the phone too: a tap during a drive must not end the app, and with it the warnings. */
    override suspend fun update(change: (Settings) -> Settings) = turn.withLock {
        try {
            store.edit { p ->
                val old = if (unsaved) state.value else read(p)
                val new = tidy(oneMode(old, change(old)))
                write(p, new)
                state.value = new
                unsaved = true
            }
            unsaved = false
        } catch (e: IOException) { Log.e("miles", "settings: ${e.message}"); Unit }
    }

    private companion object {
        val onboardingDone = booleanPreferencesKey("onboardingDone")
        val acceptedTermsVersion = intPreferencesKey("acceptedTermsVersion")
        val sound = booleanPreferencesKey("sound")
        val vibration = booleanPreferencesKey("vibration")
        val volume = floatPreferencesKey("volume")
        val warnClosingIn = booleanPreferencesKey("warnClosingIn")
        val warnTooClose = booleanPreferencesKey("warnTooClose")
        val warnPerson = booleanPreferencesKey("warnPerson")
        val warnSpeeding = booleanPreferencesKey("warnSpeeding")
        val warnLaneDrift = booleanPreferencesKey("warnLaneDrift")
        val warnLeadMoved = booleanPreferencesKey("warnLeadMoved")
        val sensitivity = floatPreferencesKey("sensitivity")
        val speedMarginKmh = intPreferencesKey("speedMarginKmh")
        val look = stringPreferencesKey("look")
        val view = stringPreferencesKey("view")
        val miles = booleanPreferencesKey("miles")
        val currency = stringPreferencesKey("currency")
        val recordTrips = booleanPreferencesKey("recordTrips")
        val keepReplayDays = intPreferencesKey("keepReplayDays")
        val incidentVideo = booleanPreferencesKey("incidentVideo")
        val savePlaces = booleanPreferencesKey("savePlaces")
        val autoStartDevice = stringPreferencesKey("autoStartDevice")
        val headUpFlipped = booleanPreferencesKey("headUpFlipped")
        val headUpBrightness = floatPreferencesKey("headUpBrightness")
        val powerSaving = booleanPreferencesKey("powerSaving")
        val surroundings = booleanPreferencesKey("surroundings")
        val showDiagnostics = booleanPreferencesKey("showDiagnostics")
        val remindBreak = booleanPreferencesKey("remindBreak")
        val secondPhone = booleanPreferencesKey("secondPhone")
        val holderPhone = stringPreferencesKey("holderPhone")
        val cameraOnly = booleanPreferencesKey("cameraOnly")
        val offRoad = booleanPreferencesKey("offRoad")
        val tiltSideLimit = intPreferencesKey("tiltSideLimit")
        val tiltNoseLimit = intPreferencesKey("tiltNoseLimit")
        val offRoadNoticeSeen = booleanPreferencesKey("offRoadNoticeSeen")

        fun read(p: Preferences): Settings {
            val d = Settings()
            return tidy(Settings(
                p[onboardingDone] ?: d.onboardingDone, p[acceptedTermsVersion] ?: d.acceptedTermsVersion,
                p[sound] ?: d.sound, p[vibration] ?: d.vibration, p[volume] ?: d.volume,
                p[warnClosingIn] ?: d.warnClosingIn, p[warnTooClose] ?: d.warnTooClose, p[warnPerson] ?: d.warnPerson,
                p[warnSpeeding] ?: d.warnSpeeding, p[warnLaneDrift] ?: d.warnLaneDrift, p[warnLeadMoved] ?: d.warnLeadMoved,
                p[sensitivity] ?: d.sensitivity, p[speedMarginKmh] ?: d.speedMarginKmh,
                named(p[look], Look.AUTO), named(p[view], ViewMode.CHASE),
                p[miles] ?: d.miles, p[currency] ?: d.currency,
                p[recordTrips] ?: d.recordTrips, p[keepReplayDays] ?: d.keepReplayDays,
                p[incidentVideo] ?: d.incidentVideo, p[savePlaces] ?: d.savePlaces, p[autoStartDevice] ?: d.autoStartDevice,
                p[headUpFlipped] ?: d.headUpFlipped, p[headUpBrightness] ?: d.headUpBrightness,
                p[powerSaving] ?: d.powerSaving, p[surroundings] ?: d.surroundings, p[showDiagnostics] ?: d.showDiagnostics,
                p[remindBreak] ?: d.remindBreak,
                p[secondPhone] ?: d.secondPhone, p[holderPhone] ?: d.holderPhone, p[cameraOnly] ?: d.cameraOnly,
                p[offRoad] ?: d.offRoad, p[tiltSideLimit] ?: d.tiltSideLimit, p[tiltNoseLimit] ?: d.tiltNoseLimit,
                p[offRoadNoticeSeen] ?: d.offRoadNoticeSeen,
            ))
        }

        fun write(p: MutablePreferences, s: Settings) {
            p[onboardingDone] = s.onboardingDone; p[acceptedTermsVersion] = s.acceptedTermsVersion
            p[sound] = s.sound; p[vibration] = s.vibration; p[volume] = s.volume
            p[warnClosingIn] = s.warnClosingIn; p[warnTooClose] = s.warnTooClose; p[warnPerson] = s.warnPerson
            p[warnSpeeding] = s.warnSpeeding; p[warnLaneDrift] = s.warnLaneDrift; p[warnLeadMoved] = s.warnLeadMoved
            p[sensitivity] = s.sensitivity; p[speedMarginKmh] = s.speedMarginKmh
            p[look] = s.look.name; p[view] = s.view.name
            p[miles] = s.miles; p[currency] = s.currency
            p[recordTrips] = s.recordTrips; p[keepReplayDays] = s.keepReplayDays
            p[incidentVideo] = s.incidentVideo; p[savePlaces] = s.savePlaces; p[autoStartDevice] = s.autoStartDevice
            p[headUpFlipped] = s.headUpFlipped; p[headUpBrightness] = s.headUpBrightness
            p[powerSaving] = s.powerSaving; p[surroundings] = s.surroundings; p[showDiagnostics] = s.showDiagnostics
            p[remindBreak] = s.remindBreak
            p[secondPhone] = s.secondPhone; p[holderPhone] = s.holderPhone; p[cameraOnly] = s.cameraOnly
            p[offRoad] = s.offRoad; p[tiltSideLimit] = s.tiltSideLimit; p[tiltNoseLimit] = s.tiltNoseLimit
            p[offRoadNoticeSeen] = s.offRoadNoticeSeen
        }

        /** One mode takes the motion sensors away that the other one needs: what was switched on last wins. */
        fun oneMode(old: Settings, new: Settings) = if (new.offRoad && new.cameraOnly && old.cameraOnly && !old.offRoad) new.copy(cameraOnly = false) else new

        /** Warnings depend on these: never pass on a value outside the documented range. */
        fun tidy(s: Settings) = s.copy(
            volume = s.volume.within(0f, 1f, 1f), sensitivity = s.sensitivity.within(0.7f, 1.3f, 1f),
            headUpBrightness = s.headUpBrightness.within(0f, 1f, 1f),
            speedMarginKmh = s.speedMarginKmh.coerceIn(0, 30), keepReplayDays = s.keepReplayDays.coerceAtLeast(0),
            tiltSideLimit = s.tiltSideLimit.coerceIn(5, 45), tiltNoseLimit = s.tiltNoseLimit.coerceIn(5, 45), offRoad = s.offRoad && !s.cameraOnly,
        )

        fun Float.within(low: Float, high: Float, fallback: Float) = if (isNaN()) fallback else coerceIn(low, high)
    }
}
