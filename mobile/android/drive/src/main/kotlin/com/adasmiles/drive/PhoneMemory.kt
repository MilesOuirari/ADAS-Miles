package com.adasmiles.drive

import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.floatPreferencesKey
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.longPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import kotlinx.coroutines.flow.first
import java.io.IOException

/** What was learned in the last drive and helps the next one to start quickly. */
internal data class LastDrive(
    /** Mounting of the camera as the engine stores it. Only valid for the same car and position in the holder. */
    val pose: FloatArray? = null, val carId: Long = 0, val turn: Int = 0,
    val detector: Int? = null, val latencyMs: Float? = null, val tier: Int = 1,
) {
    override fun equals(other: Any?) = other is LastDrive && pose.contentEquals(other.pose) && carId == other.carId && turn == other.turn &&
        detector == other.detector && latencyMs == other.latencyMs && tier == other.tier
    override fun hashCode() = 31 * pose.contentHashCode() + carId.hashCode()
}

internal class PhoneMemory(private val store: DataStore<Preferences>) {
    suspend fun read(): LastDrive = try {
        val p = store.data.first()
        LastDrive(
            p[pose]?.split(' ')?.mapNotNull { it.toFloatOrNull() }?.takeIf { it.size == POSE_SIZE && it.all(Float::isFinite) }?.toFloatArray(),
            p[carId] ?: 0, p[turn] ?: 0, p[detector], p[latency], p[tier] ?: 1,
        )
    } catch (_: IOException) { LastDrive() }

    suspend fun write(d: LastDrive) {
        try {
            store.edit { p ->
                d.pose?.let { p[pose] = it.joinToString(" "); p[carId] = d.carId; p[turn] = d.turn }
                d.detector?.let { p[detector] = it }
                d.latencyMs?.let { p[latency] = it; p[tier] = d.tier }
            }
        } catch (_: IOException) { /* The next drive learns it again. */ }
    }

    private companion object {
        const val POSE_SIZE = 6
        val pose = stringPreferencesKey("pose")
        val carId = longPreferencesKey("carId")
        val turn = intPreferencesKey("turn")
        /** Earlier versions of the app had other networks under "detector". */
        val detector = intPreferencesKey("usersNetwork")
        val latency = floatPreferencesKey("latency")
        val tier = intPreferencesKey("tier")
    }
}
