package com.adasmiles.contracts

import kotlinx.coroutines.flow.StateFlow

/** A neural network that is open now. */
data class NetworkAtWork(
    val name: String,
    /** "NPU", "GPU", "CPU" or "CPU int8". */
    val chip: String,
    val milliseconds: Float,
    /** Passes per second. The far part of the road is looked at once more, so there can be two per picture. */
    val perSecond: Float,
)

sealed interface ChipTest {
    /** Nothing was measured since the app started. */
    data object None : ChipTest
    data class Running(
        /** Finished share, 0..1. */
        val share: Float,
        /** Name of the network, empty while all of them work at once. */
        val network: String,
    ) : ChipTest
    /** [report] is plain text without personal data. */
    data class Done(val report: String) : ChipTest
}

/** Which chips of the phone the neural networks use, and how fast these are. */
interface PhoneChips {
    /** Empty between drives. Cheap enough to ask twice per second. */
    fun atWork(): List<NetworkAtWork>
    val test: StateFlow<ChipTest>
    /** Runs every network on every chip for about 20 seconds each. Does nothing during a drive. */
    fun measure()
    fun stop()
}
