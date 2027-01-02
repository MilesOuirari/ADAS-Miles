package com.adasmiles.drive.link

import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.ProFeature
import com.adasmiles.contracts.ProStatus
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.SecondPhone
import com.adasmiles.contracts.Sending
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.SharedMoment
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.drive.alerts.alertFor
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/**
 * Both sides of the link between two phones. The sending side follows the drive: it exists only while something runs,
 * the driver wants it and Bluetooth is there. Neither side holds the processor awake; the drive and the lit screen do.
 */
internal class SecondPhoneLink(
    private val radio: Radio, private val settings: StateFlow<Settings>, private val pro: StateFlow<ProStatus>,
    private val drive: StateFlow<DriveState>, private val scope: CoroutineScope,
    private val hello: Message.Hello, private val seconds: () -> Double,
) : SecondPhone {
    private val sendingFlow = MutableStateFlow<Sending>(Sending.Off)
    private val receivingFlow = MutableStateFlow<Receiving>(Receiving.Idle)
    override val bluetooth: StateFlow<Boolean> get() = radio.ready
    override val sending: StateFlow<Sending> get() = sendingFlow
    override val receiving: StateFlow<Receiving> get() = receivingFlow

    @Volatile private var sender: LinkSender? = null
    private var receiver: LinkReceiver? = null

    /** [drive] is DRIVING, DEMO or nothing. */
    private data class Wish(val on: Boolean, val radio: Boolean, val drive: DrivePhase?)

    init {
        scope.launch {
            combine(settings, pro, radio.ready, drive) { s, p, ready, d -> Wish(s.secondPhone && p.has(ProFeature.HEAD_UP), ready, d.running) }
                .distinctUntilChanged().collect(::follow)
        }
        scope.launch { drive.collect(::pass) }
    }

    private suspend fun follow(w: Wish) {
        val old = sender
        sender = null
        // Only the end of a drive is told as such; a switch turned off looks like a lost connection, which it is.
        if (w.on && w.radio) old?.finish() else old?.close()
        sendingFlow.value = if (w.on) Sending.Waiting else Sending.Off
        if (!w.on || !w.radio || w.drive == null) return
        sender = LinkSender(radio, hello, seconds) { name ->
            sendingFlow.update { if (it == Sending.Off) it else if (name == null) Sending.Waiting else Sending.Connected(name) }
        }
        pass(drive.value)
    }

    private fun pass(d: DriveState) {
        if (d.running != null) sender?.offer(d.shared(settings.value), d.reading?.time)
    }

    /** Thread of the drive: a critical warning goes out at once, not with the next state. */
    fun critical(r: Reading) = pass(drive.value.copy(reading = r))

    @Synchronized override fun connect(address: String) {
        disconnect()
        if (address.isEmpty()) return
        receivingFlow.value = Receiving.Connecting
        receiver = LinkReceiver(radio, address, seconds, scope) { receivingFlow.value = it }
    }

    @Synchronized override fun disconnect() {
        receiver?.close()
        receiver = null
    }

    private companion object {
        val DriveState.running get() = when (phase) {
            DrivePhase.STARTING, DrivePhase.DRIVING -> DrivePhase.DRIVING
            DrivePhase.DEMO -> DrivePhase.DEMO
            DrivePhase.IDLE, DrivePhase.STOPPING -> null
        }
    }
}

/** What leaves this phone. The position, the trip and the vehicle ahead with its number stay here. */
internal fun DriveState.shared(s: Settings): SharedMoment {
    val r = reading
    return SharedMoment(
        demo = phase == DrivePhase.DEMO || r?.demo == true,
        speed = r?.speed, limit = r?.limit?.takeIf { !s.offRoad || r.demo } ?: Limit.Unknown, speedMarginKmh = s.speedMarginKmh, miles = s.miles,
        alert = r?.alertFor(s)?.copy(track = 0) ?: Alert.None,
        headway = r?.headway, leadReliable = r?.leadReliable == true,
        sight = r?.sight ?: Sight.GOOD, sightReason = r?.sightReason ?: SightReason.NONE,
        calibrated = r?.calibrated == true, problems = problems, rest = restAfterS != null, waiting = waiting,
    )
}
