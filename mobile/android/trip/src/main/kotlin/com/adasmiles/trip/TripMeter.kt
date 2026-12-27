package com.adasmiles.trip

import com.adasmiles.contracts.*
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Sums up a drive. One reading per call, 1 to 20 per second; unknown speed or slope is allowed, and gaps,
 * repeated readings and jumping clocks do no harm. Not safe for several threads.
 *
 * @param restHours how long the car stood before this drive; null = unknown, counts as cold
 * @param outside air temperature in °C if somebody knows it; null = usual one for place and season
 */
class TripMeter(
    private val car: CarProfile, private val restHours: Double? = null, private val outside: Double? = null,
    constants: EnergyModel.Constants = EnergyModel.Constants(),
) {
    private val model = EnergyModel(car, constants)
    private val savings = Savings(model)
    private val events = HardEvents()
    private val motorway = MotorwayMeter()
    private val following = FollowingMeter()
    private val points = PointLog()

    private class Place(val lat: Double, val lon: Double)

    private var last: Reading? = null
    private var lastWall = 0L
    /** Last reading with a speed. */
    private var known: Reading? = null
    private var place: Place? = null

    /** Seconds since the first reading without jumps of the clock. */
    private var elapsed = 0.0
    private var distance = 0.0
    private var guessed = 0.0
    private var driving = 0.0
    private var standing = 0.0
    private var moving = false
    private var energy = 0.0
    private var idleEnergy = 0.0
    private var maxSpeed = 0.0
    private var speeding = 0.0
    private var limitKnown = 0.0
    private var night = 0.0
    private var dark: Boolean? = null
    private var skyChecked = Long.MIN_VALUE
    private val alerts = LinkedHashMap<AlertKind, Int>()
    private var alertSerial = 0L
    private val climb = Climb()

    /** The second that is being filled. The model works in steps of one second, whatever the rate of the readings. */
    private var stepS = 0.0
    private var stepM = 0.0
    private var stepRise = 0.0
    private var stepSpeed = -1.0
    private var jumpedBefore = false
    private var nowEnergy = 0.0
    private var nowMetres = 0.0
    private var nowSeconds = 0.0

    fun add(r: Reading, wallMillis: Long) {
        if (!r.time.isFinite()) return
        val before = last
        val dt = r.time - (before?.time ?: r.time)
        // A repeated or slightly late reading says nothing new.
        if (before != null && dt <= 0 && dt > -LATE_S) return
        val wallBefore = lastWall
        last = r
        lastWall = wallMillis
        countAlert(r)
        placeOf(r)?.let { place = it }
        checkSky(wallMillis)

        val speed = speedOf(r)
        val from = known
        when {
            before == null -> points.begin(r)
            dt < 0 || (dt > MAX_BRIDGE_S && !clocksAgree(dt, wallMillis - wallBefore)) -> restart()
            // Before the speed is known for the first time only the clock runs.
            from == null -> { elapsed += dt; points.idle(elapsed, r) }
            // Wait for the next known speed: then the time without one is judged as a whole.
            speed == null -> return
            r.time - from.time <= MAX_BRIDGE_S -> drive(from, r, speedOf(from) ?: 0.0, speed, r.time - from.time)
            else -> bridge(from, r, speed, r.time - from.time)
        }
        if (speed != null) known = r
    }

    val totals: TripTotals
        get() {
            val used = max(0.0, energy)
            val all = distance + guessed
            return TripTotals(
                distanceM = all, drivingS = driving, standingS = standing,
                energy = used, idleEnergy = min(idleEnergy, used), cost = used * max(0.0, car.pricePerUnit.takeIf { it.isFinite() } ?: 0.0),
                co2Kg = used * EnergyModel.co2PerUnit(car.energy),
                climbM = climb.metres, maxSpeed = maxSpeed,
                hardBrakes = events.brakes, hardStarts = events.starts, hardCorners = events.corners,
                speedingS = speeding, limitKnownS = limitKnown,
                closeFollowingS = following.close, followingS = following.all,
                nightS = night, alerts = alerts.toMap(),
                coverage = if (all > 0) distance / all else 1.0,
                motorwayM = motorway.metres, avoidable = savings.byTip(), learnedFactor = EnergyModel.learned(car),
            )
        }

    /** Smoothed present use per 100 km, or per hour while the last reading is slower than [PER_HOUR_BELOW]; null = unknown. Never negative. */
    val energyNow: Double?
        get() {
            val r = last ?: return null
            val speed = speedOf(r) ?: return null
            if (nowSeconds < 1) return null
            val value = if (speed < PER_HOUR_BELOW) nowEnergy / nowSeconds * 3600 else nowEnergy / max(nowMetres, 1.0) * 100_000
            return value.coerceIn(0.0, 99.9)
        }

    /** Reduced to at most `max` points for diagrams. */
    fun points(max: Int = 600): List<TripPoint> = points.reduced(max)

    // Reading by reading

    /** The clock started anew: nothing is known about the time in between. */
    private fun restart() {
        known = null
        dropStep(-1.0)
    }

    /** Forgets everything that needs an unbroken row of readings. */
    private fun dropStep(speed: Double) {
        stepSpeed = speed
        stepS = 0.0; stepM = 0.0; stepRise = 0.0
        events.reset()
        following.reset()
        motorway.reset()
    }

    /** From one known speed to the next, at most [MAX_BRIDGE_S] apart. */
    private fun drive(a: Reading, b: Reading, v0: Double, v1: Double, span: Double) {
        val steps = max(1, Math.ceil(span / STEP_S - 1e-6).toInt())
        val dt = span / steps
        for (i in 0 until steps) {
            val from = v0 + (v1 - v0) * i / steps
            val to = v0 + (v1 - v0) * (i + 1) / steps
            val mean = (from + to) / 2
            // Position noise of a standing car must not add up to kilometres.
            moving = if (moving) mean > STOP_SPEED else mean > GO_SPEED
            val metres = if (moving) mean * dt else 0.0
            elapsed += dt
            distance += metres
            if (moving) driving += dt else standing += dt
            if (dark == true) night += dt
            val slope = slopeOf(b)
            stepS += dt
            stepM += metres
            stepRise += metres * (slope ?: 0.0)
            if (slope != null) climb.add(metres * slope)
            if (stepS >= STEP_S - 1e-6) finishStep(b)
        }
        limits(b, v1, min(span, 2.0))
        events.add(b, v1, span)
        following.add(b, v1, span)
        motorway.add(b.limit, v1, (v0 + v1) / 2 * span, span)
    }

    private fun finishStep(r: Reading) {
        val mean = stepM / stepS
        val from = if (stepSpeed < 0) mean else stepSpeed
        // A speed that jumps faster than any car can brake is a correction of the sensor, not a movement.
        val jumped = abs(mean - from) > MAX_ACCELERATION * stepS
        val start = if (jumped) mean else from
        val slope = if (stepM > 0.1) stepRise / stepM else 0.0
        val used = model.step(start, mean, slope, stepS) + model.warmUp(elapsed - stepS, elapsed, restHours)
        count(used, stepM, stepS, mean)
        savings.add(start, mean, slope, stepS)
        points.add(elapsed, stepM, stepS, used, r)
        // The step after a jump still contains half of the wild value.
        if (!jumped && !jumpedBefore) maxSpeed = max(maxSpeed, mean)
        jumpedBefore = jumped
        stepSpeed = mean
        stepS = 0.0; stepM = 0.0; stepRise = 0.0
    }

    private fun count(used: Double, metres: Double, seconds: Double, speed: Double) {
        energy += used
        if (speed < 0.3) idleEnergy += max(0.0, used)
        val keep = exp(-seconds / NOW_S)
        // Fresh start when the unit changes between per hour and per 100 km.
        if (metres / seconds > PER_HOUR_BELOW && nowSeconds > 0 && nowMetres / nowSeconds < PER_HOUR_BELOW / 2) { nowEnergy = 0.0; nowMetres = 0.0; nowSeconds = 0.0 }
        nowEnergy = nowEnergy * keep + used
        nowMetres = nowMetres * keep + metres
        nowSeconds = nowSeconds * keep + seconds
    }

    /** A longer time without speed. The straight line between both places is the least the car has driven. */
    private fun bridge(a: Reading, b: Reading, speed: Double, span: Double) {
        val start = placeOf(a)?.takeIf { a.gpsOk }
        val end = placeOf(b)?.takeIf { b.gpsOk }
        val line = if (start != null && end != null) metresBetween(start, end) else null
        val even = ((speedOf(a) ?: 0.0) + speed) / 2 * span
        val metres = when {
            line != null && line / span <= MAX_SPEED -> max(0.0, line - PLACE_NOISE_M)
            line == null && span <= MAX_GUESS_S -> even
            else -> 0.0
        }
        val mean = metres / span
        elapsed += span
        guessed += metres
        if (mean > GO_SPEED) {
            driving += span
            val used = max(0.0, model.steady(mean)) * span
            count(used, metres, span, mean)
            points.add(elapsed, metres, span, used, b)
        } else {
            standing += span
            points.idle(elapsed, b)
        }
        if (dark == true) night += span
        dropStep(speed)
    }

    private fun limits(r: Reading, speed: Double, dt: Double) {
        when (val limit = r.limit) {
            is Limit.Unknown -> {}
            is Limit.None -> limitKnown += dt
            // Whether the road is wet is not known.
            is Limit.Kmh -> if (!limit.wetOnly && limit.value in 5..150) {
                limitKnown += dt
                if (speed * 3.6 > limit.value + SPEEDING_MARGIN_KMH) speeding += dt
            }
        }
    }

    private fun countAlert(r: Reading) {
        val a = r.alert
        if (a.kind != AlertKind.NONE && a.serial != alertSerial) alerts[a.kind] = (alerts[a.kind] ?: 0) + 1
        if (a.serial != 0L) alertSerial = a.serial
    }

    /** Night and usual temperature change slowly: once a minute is enough. */
    private fun checkSky(wall: Long) {
        val p = place
        if (dark != null && abs(wall - skyChecked) < 60_000) return
        if (p != null) dark = Sky.isNight(wall, p.lat, p.lon)
        if (p != null || skyChecked == Long.MIN_VALUE) {
            model.temperature = outside ?: if (p != null) Sky.usualTemperature(wall, p.lat, p.lon) else Sky.usualTemperature(wall)
            skyChecked = wall
        }
    }

    companion object {
        /** Below this speed (m/s) [energyNow] is per hour instead of per 100 km. */
        const val PER_HOUR_BELOW = 1.5
        /** Above the limit before it counts: speedometers and signs read by a camera are not exact. */
        const val SPEEDING_MARGIN_KMH = 5

        private const val STEP_S = 1.0
        private const val LATE_S = 2.0
        private const val NOW_S = 5.0
        /** So long the speed is taken as changing evenly between two readings. */
        private const val MAX_BRIDGE_S = 10.0
        /** Without places, the speeds before and after say something for so long. */
        private const val MAX_GUESS_S = 300.0
        private const val GO_SPEED = 0.8
        private const val STOP_SPEED = 0.4
        private const val MAX_SPEED = 90.0
        private const val MAX_ACCELERATION = 12.0
        private const val PLACE_NOISE_M = 20.0

        private fun speedOf(r: Reading): Double? = r.speed?.toDouble()?.takeIf { it.isFinite() && it < MAX_SPEED && it > -MAX_SPEED }?.let { max(0.0, it) }
        private fun slopeOf(r: Reading): Double? = r.slope?.toDouble()?.takeIf { it.isFinite() && abs(it) <= 0.35 }

        private fun placeOf(r: Reading): Place? {
            val lat = r.latitude ?: return null
            val lon = r.longitude ?: return null
            return if (abs(lat) <= 90 && abs(lon) <= 180 && !(lat == 0.0 && lon == 0.0)) Place(lat, lon) else null
        }

        private fun metresBetween(a: Place, b: Place): Double {
            val north = Math.toRadians(b.lat - a.lat)
            val east = Math.toRadians((b.lon - a.lon + 540) % 360 - 180) * cos(Math.toRadians((a.lat + b.lat) / 2))
            return hypot(north, east) * 6_371_000
        }

        /** The wall clock may be corrected at any time, but both clocks rarely jump by the same amount. */
        private fun clocksAgree(dt: Double, wallMillis: Long) = abs(wallMillis / 1000.0 - dt) <= 5 + dt * 0.05 && dt <= 3600
    }
}
