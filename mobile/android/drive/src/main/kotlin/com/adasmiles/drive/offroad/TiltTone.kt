package com.adasmiles.drive.offroad

import com.adasmiles.contracts.OffRoad
import com.adasmiles.contracts.Settings
import com.adasmiles.trip.TiltLimit

/** Says once that the car leans as far as the driver has allowed, at the moment at which the screen changes its colour. */
internal class TiltTone {
    private val side = TiltLimit()
    private val nose = TiltLimit()
    private var due = false

    /** `o` null = the mode is off. `play`: false = another sound is playing, and this one comes after it if it is still true then. */
    fun update(o: OffRoad?, s: Settings, play: () -> Boolean) {
        val before = side.over to nose.over
        side.update(o?.side, s.tiltSideLimit)
        nose.update(o?.nose, s.tiltNoseLimit)
        if ((side.over && !before.first) || (nose.over && !before.second)) due = true
        if (!side.over && !nose.over) due = false
        if (due && play()) due = false
    }
}
