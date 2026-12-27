package com.adasmiles.trip

import com.adasmiles.contracts.*

object FuelLearning {
    /** New factor from the last two full fill-ups and the model's sum in between; unchanged if implausible. */
    fun learn(car: CarProfile, fillUps: List<FillUp>, trips: List<TripRecord>): Double = car.learnedFactor
}

object Coach {
    fun score(t: TripTotals): DriveScore? = null
    fun tips(trip: TripRecord, car: CarProfile, earlier: List<TripRecord>): List<Tip> = emptyList()
}

object ProRules {
    const val TRIAL_DAYS = 14
    /** `latestSeen` protects against a clock that was set back. */
    fun status(firstStart: Long, latestSeen: Long, now: Long, subscribed: Boolean, passUntil: Long?): ProStatus = ProStatus()
}
