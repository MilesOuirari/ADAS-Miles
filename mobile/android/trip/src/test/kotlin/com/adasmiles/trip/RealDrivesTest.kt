package com.adasmiles.trip

import com.adasmiles.contracts.*
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.expm1
import kotlin.math.ln

/**
 * The finished trip meter on thousands of real drives with measured use; only cars that were not used for fitting.
 * Needs the file made by validation/prepare_ved.py, given as MILES_DRIVES; without it the test is skipped.
 */
class RealDrivesTest {
    private class Drive(
        val car: Int, val kind: Int, val training: Boolean, val day: Double, val profile: CarProfile, val rest: Double?, val usual: Double,
        val published: Double, val used: Double, val v: FloatArray, val slope: FloatArray,
    ) {
        lateinit var totals: TripTotals
        val km get() = totals.distanceM / 1000
        fun error(factor: Double = 1.0, reference: Double = used) = ln(totals.energy * factor / reference)
    }

    private fun read(bytes: ByteArray): List<Drive> {
        val b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        return buildList {
            while (b.hasRemaining()) {
                val car = b.getInt()
                val kind = b.getInt()
                val training = b.getInt() != 0
                val n = b.getInt()
                val d = DoubleArray(9) { b.getDouble() }
                val profile = CarProfile(
                    id = car.toLong(), energy = listOf(Energy.PETROL, Energy.HYBRID, Energy.ELECTRIC)[kind],
                    massKg = d[1], dragAreaM2 = d[2], powerKw = d[3], displacementL = d[4], officialPer100Km = null,
                )
                add(Drive(car, kind, training, d[0], profile, d[5].takeIf { it.isFinite() }, d[6], d[7], d[8], FloatArray(n) { b.getFloat() }, FloatArray(n) { b.getFloat() }))
            }
        }
    }

    /** American cars without automatic engine stop; electricity is compared at the battery. */
    private val constants = EnergyModel.Constants(idleShare = 1.0, charging = 1.0)

    private fun run(d: Drive) {
        val meter = TripMeter(d.profile, d.rest, d.usual, constants)
        for (i in d.v.indices) meter.add(Reading(time = i.toDouble(), speed = d.v[i], slope = d.slope[i]), i * 1000L)
        d.totals = meter.totals
    }

    private class Quality(errors: List<Double>) {
        private val sizes = errors.map { abs(expm1(it)) }.sorted()
        val n = sizes.size
        val bias = expm1(FuelLearning.median(errors))
        val median = FuelLearning.median(sizes)
        fun quantile(q: Double) = sizes[((n - 1) * q).toInt()]
        override fun toString() = "n %5d  bias %+5.1f %%  median %4.1f %%  75 %% %4.1f %%  90 %% %4.1f %%".format(n, bias * 100, median * 100, quantile(.75) * 100, quantile(.9) * 100)
    }

    /** Factor from all other trips of the same car, as fill-ups give it. */
    private fun afterLearning(drives: List<Drive>) = drives.groupBy { it.car }.values.filter { it.size >= 6 }.flatMap { g ->
        val used = g.sumOf { it.used }
        val expected = g.sumOf { it.totals.energy }
        g.map { it.error((used - it.used) / (expected - it.totals.energy)) }
    }

    /** The real learning: full tank every 100 km, each trip judged with the factor known before it. */
    private fun withFillUps(drives: List<Drive>) = drives.groupBy { it.car }.values.flatMap { all ->
        val errors = mutableListOf<Double>()
        val fillUps = mutableListOf<FillUp>()
        val trips = mutableListOf<TripRecord>()
        var tank = 0.0
        var km = 0.0
        var filledAt = 0.0
        for (d in all.sortedBy { it.day }) {
            val start = (d.day * 86_400_000).toLong()
            val end = start + d.v.size * 1000L
            if (fillUps.isEmpty()) fillUps += FillUp(1, d.car.toLong(), start - 1, 40.0, 1.0, true, 0.0)
            if (fillUps.size > 1) errors += d.error(FuelLearning.learn(d.profile, fillUps, trips))
            trips += TripRecord(carId = d.car.toLong(), startMillis = start, endMillis = end, zoneId = "UTC", totals = d.totals)
            tank += d.used
            km += d.km
            if (km - filledAt >= 100) { fillUps += FillUp(1, d.car.toLong(), end + 1, tank, 1.0, true, km); tank = 0.0; filledAt = km }
        }
        errors
    }

    /** Prints everything and returns the median error before and after learning. */
    private fun report(drives: List<Drive>, name: String): Pair<Double, Double> {
        drives.forEach(::run)
        val first = Quality(drives.map { it.error() })
        val learned = Quality(afterLearning(drives))
        println("$name: ${drives.map { it.car }.distinct().size} cars, ${drives.sumOf { it.km }.toInt()} km")
        println("  before learning       $first")
        println("  other trips           $learned")
        println("  fill-ups every 100 km ${withFillUps(drives).takeIf { it.isNotEmpty() }?.let { Quality(it) } ?: "-"}")
        println("  per car, before       ${Quality(drives.groupBy { it.car }.values.map { g -> FuelLearning.median(g.map { it.error() }) })}")
        println("  published formula     ${Quality(drives.map { it.error(reference = it.published) })}")
        return first.median to learned.median
    }

    @Test fun `half of the cars of the Vehicle Energy Dataset`() {
        val file = System.getenv("MILES_DRIVES")?.let(::File)
        assumeTrue("no drives given", file != null && file.exists())
        val drives = read(file!!.readBytes())
        val goals = listOf(Triple("petrol", 0.10, 0.07), Triple("hybrid", 0.15, 0.12), Triple("electric", 0.18, 0.12))
        val results = goals.mapIndexed { kind, (name, _, _) ->
            val (fitted, unseen) = drives.filter { it.kind == kind }.partition { it.training }
            assertTrue("only ${unseen.size} drives", unseen.size > 400)
            report(fitted, "$name, cars used for fitting")
            report(unseen, "$name, unseen cars")
        }
        goals.zip(results).forEach { (goal, result) ->
            val (name, before, after) = goal
            assertTrue("$name before learning: ${result.first}", result.first < before)
            assertTrue("$name after learning: ${result.second}", result.second < after)
        }
    }
}
