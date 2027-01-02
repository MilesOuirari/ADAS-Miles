package com.adasmiles.drive.offroad

import com.adasmiles.drive.comeback.Comeback
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.distinctUntilChanged

/** Keeps the promise about the way of the last drive, however that drive ended. A drive that runs does it at its own end. */
internal class WayTidy(
    private val way: WayFile,
    private val keepPlaces: () -> Boolean,
    private val driving: () -> Boolean,
    /** A drive has just died and may go on in a moment. */
    private val cutOff: () -> Boolean,
    private val pause: suspend (Long) -> Unit = ::delay,
) {
    /** The app starts or comes to the screen, or the driver changed his mind about places. */
    fun now() { if (!driving() && !cutOff()) way.tidy(keepPlaces()) }

    suspend fun watch(wishes: Flow<Boolean>) {
        // Android may not bring the drive back, and nobody would look again.
        if (cutOff()) { pause(Comeback.FRESH_MS + A_MOMENT_MS); now() }
        wishes.distinctUntilChanged().collect { now() }
    }

    private companion object { const val A_MOMENT_MS = 15_000L }
}
