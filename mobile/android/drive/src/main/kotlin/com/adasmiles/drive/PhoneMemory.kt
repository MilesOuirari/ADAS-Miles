package com.adasmiles.drive

import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.floatPreferencesKey
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.longPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import com.adasmiles.contracts.OffRoadPacket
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

    /** What the off-road mode learned about the phone in this car and position, above all the zero of its tilt meter. Null = nothing. */
    suspend fun offRoad(car: Long, turn: Int): FloatArray? = try {
        store.data.first()[rough(car, turn)]?.split(' ')?.mapNotNull { it.toFloatOrNull() }?.takeIf { it.size == OffRoadPacket.KEPT && it.none(Float::isNaN) }?.toFloatArray()
    } catch (_: IOException) { null }

    suspend fun keepOffRoad(car: Long, turn: Int, values: FloatArray) {
        // Infinite is how the core says that it does not know how exact a value is.
        if (values.size != OffRoadPacket.KEPT || values.any(Float::isNaN)) return
        try { store.edit { it[rough(car, turn)] = values.joinToString(" ") } } catch (_: IOException) { /* The driver sets zero again. */ }
    }

    /** The phone was moved: of this car nothing is true any more, in no position. */
    suspend fun forgetOffRoad(car: Long) {
        try { store.edit { p -> TURNS.forEach { p -= rough(car, it) } } } catch (_: IOException) { }
    }

    private companion object {
        const val POSE_SIZE = 6
        val TURNS = listOf(0, 90, 180, 270)
        fun rough(car: Long, turn: Int) = stringPreferencesKey("offRoad.$car.$turn")
        val pose = stringPreferencesKey("pose")
        val carId = longPreferencesKey("carId")
        val turn = intPreferencesKey("turn")
        /** Earlier versions of the app had other networks under "detector". */
        val detector = intPreferencesKey("usersNetwork")
        val latency = floatPreferencesKey("latency")
        val tier = intPreferencesKey("tier")
    }
}
