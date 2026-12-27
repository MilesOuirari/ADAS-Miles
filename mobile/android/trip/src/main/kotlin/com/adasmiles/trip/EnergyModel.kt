package com.adasmiles.trip

import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.isElectric
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow

/**
 * Fuel or electricity a car needs for its movement, from physics and a few constants that were
 * fitted on laboratory tests and real drives (docs/consumption.md). Results are litres, or kilowatt
 * hours taken from the socket, and already contain [CarProfile.learnedFactor].
 */
class EnergyModel(car: CarProfile, private val constants: Constants = Constants()) {

    /** Assumptions that depend on the car or the country rather than on physics. */
    data class Constants(
        /** Share of a standstill in which a combustion engine runs. Many cars stop it, many drivers switch that off. */
        val idleShare: Double = 0.7,
        /** Battery to socket: losses of the charger and the battery. */
        val charging: Double = 0.90,
        /** Use the official consumption as a hint. */
        val official: Boolean = true,
    )

    private val energy = car.energy
    private val mass = car.massKg.orElse(1400.0).coerceIn(500.0, 5000.0)
    private val dragArea = car.dragAreaM2.orElse(0.68).coerceIn(0.2, 4.0)
    private val power = car.powerKw.orElse(85.0).coerceIn(15.0, 1000.0)
    /** Without an entry the usual 60 kW per litre are assumed. */
    private val litres = car.displacementL.orElse(power / 60).coerceIn(0.5, 8.0)
    private val burner = Burner.of(energy, litres)

    /** Air outside in °C. */
    var temperature = 10.0
        set(value) { field = if (value.isFinite()) value.coerceIn(-35.0, 45.0) else 10.0 }

    private val scale = 1 / unitKwh(energy).let { if (energy.isElectric) constants.charging else it } * learned(car) * officialHint(car)

    /**
     * Use while the speed changes evenly from [v0] to [v1] (m/s) within [dt] seconds on a road with the gradient
     * [slope]. Meant for steps of about a second. Negative while a battery is charged by braking; a hybrid
     * then saves that much fuel later, so only the sum of many steps means litres.
     */
    fun step(v0: Double, v1: Double, slope: Double, dt: Double): Double {
        if (!(dt > 0) || !v0.isFinite() || !v1.isFinite()) return 0.0
        return kilowatts((v0 + v1) / 2, (v1 - v0) / dt, if (slope.isFinite()) slope.coerceIn(-0.3, 0.3) else 0.0) * dt / 3600 * scale
    }

    /** Use per second at an even speed. */
    fun steady(v: Double, slope: Double = 0.0) = step(v, v, slope, 1.0)

    /**
     * Extra use because engine and gearbox are cold, as a share of the whole start-up loss that falls between two
     * moments after the start (seconds). `restHours` = how long the car stood before.
     */
    fun warmUp(from: Double, to: Double, restHours: Double?): Double {
        if (energy.isElectric || to <= from) return 0.0
        val cooled = if (restHours == null) 1.0 else 1 - exp(-max(restHours, 0.0) / 3)
        val kwh = litres * (0.15 + 0.002 * cold) * cooled
        return kwh * (exp(-from / WARM_UP_S) - exp(-to / WARM_UP_S)) * scale
    }

    private val cold get() = max(0.0, 20 - temperature)

    /** Power taken from the tank or battery. */
    private fun kilowatts(v: Double, a: Double, slope: Double): Double {
        val rolling = if (v > 0.1) mass * G * (0.0072 + (if (energy.isElectric) 0.0001 else 0.00021) * v) * 1.17 * (1 + 0.005 * cold) else 0.0
        val air = 0.5 * 1.293 * 273 / (273 + temperature) * dragArea * 1.045 * v * v
        val climbing = if (v > 0.1) mass * G * slope else 0.0
        val wheel = (rolling + air + climbing + 1.03 * mass * a) * v / 1000
        return when (energy) {
            Energy.ELECTRIC -> electric(v, wheel)
            Energy.HYBRID -> hybrid(v, wheel)
            else -> burner.kilowatts(v, wheel, power, constants.idleShare)
        }
    }

    private fun electric(v: Double, wheel: Double): Double {
        val drive = if (wheel > 0) wheel / 0.92 else wheel * 0.84 * ((v - 3.8) / 3).coerceIn(0.0, 1.0)
        val losses = if (v > 0.3) 0.0016 * power else 0.0
        val comfort = 0.58 + 0.122 * (18 - temperature).coerceIn(0.0, 22.0) + 0.058 * (temperature - 22).coerceIn(0.0, 15.0)
        return drive + losses + comfort
    }

    /** Full hybrid: brakes into its battery and stops the engine at low load, so only a mean efficiency remains. */
    private fun hybrid(v: Double, wheel: Double): Double {
        val drive = if (wheel > 0) wheel / (0.95 - 0.3 * exp(-v / 8)) else 0.0
        val regained = min(max(-wheel, 0.0), 0.015 * mass) * 0.45 * ((v - 2) / 2).coerceIn(0.0, 1.0)
        val friction = 0.5 * litres * v / 27.78
        return (drive + 0.96 + 0.033 * cold - regained) / 0.385 + friction
    }

    /**
     * Willans line: an engine turns every extra kilowatt into fuel at nearly the same rate and pays a friction
     * on top that grows with displacement and speed. In gear without load the fuel is cut off.
     */
    private class Burner(
        private val litres: Double, private val friction: Double, private val lowGear: Double,
        private val ratedSpeed: Double, private val minSpeed: Double, private val speedAt100: Double,
    ) {
        fun kilowatts(v: Double, wheel: Double, rated: Double, idleShare: Double): Double {
            val gearbox = 0.95 - 0.85 * exp(-v / lowGear)
            val load = (if (wheel > 0) wheel / gearbox else wheel * gearbox) + ACCESSORIES
            val idle = (ACCESSORIES + frictionAt(IDLE_SPEED)) / INDICATED * 1.3
            if (v < 0.3) return idle * idleShare
            val turns = if (v > 1.5) maxOf(speedAt100 * v / 27.78, ratedSpeed * (load / rated).coerceIn(0.0, 1.0), minSpeed) else IDLE_SPEED
            val running = max(0.0, load + frictionAt(turns)) / INDICATED
            // Below second gear the clutch is open and the engine keeps itself running.
            return if (v < 5) max(running, idle) else running
        }

        /** Kilowatts lost inside the engine; `turns` per minute. */
        private fun frictionAt(turns: Double) = (friction + 0.1 * turns / 1000) * 100 * litres * turns / 120 / 1000

        companion object {
            private const val ACCESSORIES = 1.3
            private const val INDICATED = 0.42
            private const val IDLE_SPEED = 750.0

            fun of(energy: Energy, litres: Double) =
                if (energy == Energy.DIESEL) Burner(litres, 0.95, 8.0, 4500.0, 1180.0, 1800 * (litres / 2).pow(-0.3))
                else Burner(litres, 1.2, 12.0, 6000.0, 1020.0, 2150 * (litres / 1.6).pow(-0.2))
        }
    }

    private fun officialHint(car: CarProfile): Double {
        val official = car.officialPer100Km ?: return 1.0
        if (!constants.official || !official.isFinite() || official <= 0) return 1.0
        val ratio = official * REAL_WORLD_GAP / typicalPer100Km()
        // A plug-in hybrid or a typing error, no property of the engine.
        if (ratio !in 0.55..1.8) return 1.0
        return ratio.pow(OFFICIAL_WEIGHT)
    }

    /** Model without corrections on a mixed drive at 14 °C, the reference temperature of the official test. */
    internal fun typicalPer100Km(): Double {
        val before = temperature
        temperature = 14.0
        var used = 0.0
        var metres = 0.0
        for (leg in MIXED_DRIVE) leg.steps { v0, v1 ->
            used += kilowatts((v0 + v1) / 2, v1 - v0, 0.0) / 3600
            metres += (v0 + v1) / 2
        }
        temperature = before
        return used / (if (energy.isElectric) constants.charging else unitKwh(energy)) / metres * 100_000
    }

    /** Speeding up to [v] m/s, holding it for [hold] seconds, braking to a halt and waiting [halt] seconds. */
    private class Leg(val v: Double, val hold: Int, val halt: Int) {
        fun steps(each: (Double, Double) -> Unit) {
            val up = max(1, (v / 0.7).toInt())
            val down = max(1, (v / 0.8).toInt())
            for (i in 0 until up) each(v * i / up, v * (i + 1) / up)
            repeat(hold) { each(v, v) }
            for (i in 0 until down) each(v * (down - i) / down, v * (down - i - 1) / down)
            repeat(halt) { each(0.0, 0.0) }
        }
    }

    companion object {
        private const val G = 9.81
        private const val WARM_UP_S = 200.0
        /** Real use above the official WLTP value, measured by the on-board meters of cars in the EU. */
        internal const val REAL_WORLD_GAP = 1.19
        /** How far the official value of a car predicts its deviation from the model in other traffic. */
        private const val OFFICIAL_WEIGHT = 0.45
        /** For the model as demanding as the official test cycle (WLTC class 3b): within 0.5 % for eight kinds of car. */
        private val MIXED_DRIVE = listOf(
            Leg(8.0, 40, 50), Leg(12.0, 35, 50), Leg(6.0, 60, 40), Leg(17.0, 50, 31), Leg(18.0, 60, 20), Leg(8.0, 85, 40),
            Leg(18.0, 70, 25), Leg(26.0, 135, 30), Leg(19.0, 70, 5), Leg(30.0, 5, 30), Leg(33.0, 85, 37),
        )

        /** Limits of [CarProfile.learnedFactor]; outside something other than the car is wrong. */
        val FACTORS = 0.6..1.6

        internal fun learned(car: CarProfile) = car.learnedFactor.let { if (it.isFinite() && it > 0) it.coerceIn(FACTORS) else 1.0 }

        /** Lower heating value of a litre in kWh, with the usual share of bio fuel; 1 for electricity. */
        fun unitKwh(energy: Energy) = when (energy) {
            Energy.PETROL, Energy.HYBRID -> 8.6
            Energy.DIESEL -> 9.85
            Energy.LPG -> 6.9
            Energy.ELECTRIC -> 1.0
        }

        /**
         * Kilograms of CO2 per litre or kilowatt hour. Fuels: burning only. Electricity: German grid of 2025,
         * per kilowatt hour used.
         */
        fun co2PerUnit(energy: Energy) = when (energy) {
            Energy.PETROL, Energy.HYBRID -> 2.37
            Energy.DIESEL -> 2.65
            Energy.LPG -> 1.64
            Energy.ELECTRIC -> 0.344
        }

        private fun Double.orElse(other: Double) = if (isFinite() && this > 1e-3) this else other
    }
}
