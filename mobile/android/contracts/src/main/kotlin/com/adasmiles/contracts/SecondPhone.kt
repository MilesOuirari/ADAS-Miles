package com.adasmiles.contracts

import kotlinx.coroutines.flow.StateFlow

/**
 * Two phones in one car: one stands in the holder and watches the road, the other lies flat on the dashboard and shows
 * speed, limit and warnings in the windscreen. They talk over Bluetooth, directly and only with each other.
 */
interface SecondPhone {
    /** Bluetooth is switched on and the app may use it. */
    val bluetooth: StateFlow<Boolean>

    /** Of the phone in the holder. It sends while [Settings.secondPhone] is on and a drive or the demo runs. */
    val sending: StateFlow<Sending>

    /** Of the phone on the dashboard. */
    val receiving: StateFlow<Receiving>

    /** Connects with the paired phone in the holder, again and again until [disconnect]. */
    fun connect(address: String)
    fun disconnect()
}

sealed interface Sending {
    data object Off : Sending
    data object Waiting : Sending
    /** [name] of the phone on the dashboard. */
    data class Connected(val name: String) : Sending
}

sealed interface Receiving {
    data object Idle : Receiving
    data object Connecting : Receiving
    /** [moment] is never older than a second. */
    data class Connected(val moment: SharedMoment) : Receiving
    /** Nothing fresh arrives any more. The app goes on trying. */
    data object Lost : Receiving
    /** The other phone has ended its drive. The next one appears by itself. */
    data object Ended : Receiving
    /** The apps do not understand each other. [other] is name and version of the app on the other phone. */
    data class WrongVersion(val other: String) : Receiving
}

/**
 * Everything the second phone gets to know: what its head-up display shows, and nothing about places or the trip.
 * SI units, null = not known.
 */
data class SharedMoment(
    val demo: Boolean = false,
    val speed: Float? = null,
    val limit: Limit = Limit.Unknown,
    /** The same choices as on the phone in the holder: both must call the same speed too fast, in the same unit. */
    val speedMarginKmh: Int = 0, val miles: Boolean = false,
    val alert: Alert = Alert.None,
    /** Seconds behind the vehicle ahead. */
    val headway: Float? = null, val leadReliable: Boolean = false,
    val sight: Sight = Sight.GOOD, val sightReason: SightReason = SightReason.NONE,
    val calibrated: Boolean = false,
    val problems: Set<Problem> = emptySet(),
    /** The driver is reminded of a break. */
    val rest: Boolean = false,
    /** The car stands for long and the camera rests, see [DriveState.waiting]. */
    val waiting: Boolean = false,
)
