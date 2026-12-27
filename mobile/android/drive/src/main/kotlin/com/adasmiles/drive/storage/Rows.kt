package com.adasmiles.drive.storage

import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.TipKind
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.trip.LogbookEntry
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.doubleOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import kotlinx.serialization.json.putJsonObject
import java.nio.ByteBuffer

/** An unknown name comes from a newer version of the app: fall back instead of failing. */
internal inline fun <reified E : Enum<E>> named(name: String?, fallback: E): E = enumValues<E>().firstOrNull { it.name == name } ?: fallback

internal fun CarRow.toProfile() = CarProfile(
    id, name, named(energy, Energy.PETROL), massKg, dragAreaM2, powerKw, displacementL, officialPer100Km, learnedFactor,
    pricePerUnit, widthM, lensToBumperM, lensOffsetM, plate, odometerKm, paint,
)

internal fun CarProfile.toRow(chosenMillis: Long) = CarRow(
    id, name, energy.name, massKg, dragAreaM2, powerKw, displacementL, officialPer100Km, learnedFactor,
    pricePerUnit, widthM, lensToBumperM, lensOffsetM, plate, odometerKm, paint, chosenMillis,
)

internal fun FillUpRow.toFillUp() = FillUp(id, carId, timeMillis, amount, pricePerUnit, full, odometerKm)
internal fun FillUp.toRow() = FillUpRow(id, carId, timeMillis, amount, pricePerUnit, full, odometerKm)

internal fun TripRow.toRecord() = TripRecord(
    id, carId, startMillis, endMillis, zoneId, Totals.read(totals), startLat, startLon, endLat, endLon, startPlace, endPlace,
    odometerStartKm, odometerEndKm, named(purpose, TripPurpose.OPEN), BusinessDetails(destination, reason, partner, detour), note, file, demo,
)

internal fun TripRecord.toRow(open: Boolean = false) = TripRow(
    id, carId, startMillis, endMillis, zoneId, Totals.write(totals), startLat, startLon, endLat, endLon, startPlace, endPlace,
    odometerStartKm, odometerEndKm, purpose.name, business.destination, business.reason, business.partner, business.detour, note, file, demo, open,
)

internal fun LogbookRow.toEntry() = LogbookEntry(sequence, tripId, writtenMillis, content, previousHash, hash)

/** [TripTotals] as JSON. Missing values get their default, so old trips stay readable. */
internal object Totals {
    fun write(t: TripTotals): String = buildJsonObject {
        put("distanceM", t.distanceM); put("drivingS", t.drivingS); put("standingS", t.standingS)
        put("energy", t.energy); put("idleEnergy", t.idleEnergy); put("cost", t.cost); put("co2Kg", t.co2Kg)
        put("climbM", t.climbM); put("maxSpeed", t.maxSpeed)
        put("hardBrakes", t.hardBrakes); put("hardStarts", t.hardStarts); put("hardCorners", t.hardCorners)
        put("speedingS", t.speedingS); put("limitKnownS", t.limitKnownS)
        put("closeFollowingS", t.closeFollowingS); put("followingS", t.followingS)
        put("nightS", t.nightS); put("coverage", t.coverage); put("motorwayM", t.motorwayM)
        t.learnedFactor?.let { put("learnedFactor", it) }
        putJsonObject("alerts") { t.alerts.forEach { (k, n) -> put(k.name, n) } }
        putJsonObject("avoidable") { t.avoidable.forEach { (k, v) -> put(k.name, v) } }
    }.toString()

    fun read(json: String): TripTotals {
        val o = runCatching { Json.parseToJsonElement(json).jsonObject }.getOrNull() ?: return TripTotals()
        fun d(key: String) = o[key]?.jsonPrimitive?.doubleOrNull
        fun n(key: String) = o[key]?.jsonPrimitive?.intOrNull ?: 0
        fun map(key: String) = (o[key] as? JsonObject).orEmpty()
        return TripTotals(
            distanceM = d("distanceM") ?: 0.0, drivingS = d("drivingS") ?: 0.0, standingS = d("standingS") ?: 0.0,
            energy = d("energy") ?: 0.0, idleEnergy = d("idleEnergy") ?: 0.0, cost = d("cost") ?: 0.0, co2Kg = d("co2Kg") ?: 0.0,
            climbM = d("climbM") ?: 0.0, maxSpeed = d("maxSpeed") ?: 0.0,
            hardBrakes = n("hardBrakes"), hardStarts = n("hardStarts"), hardCorners = n("hardCorners"),
            speedingS = d("speedingS") ?: 0.0, limitKnownS = d("limitKnownS") ?: 0.0,
            closeFollowingS = d("closeFollowingS") ?: 0.0, followingS = d("followingS") ?: 0.0,
            nightS = d("nightS") ?: 0.0, coverage = d("coverage") ?: 1.0, motorwayM = d("motorwayM") ?: 0.0,
            learnedFactor = d("learnedFactor"),
            alerts = map("alerts").mapNotNull { (k, v) -> AlertKind.entries.find { it.name == k }?.let { it to (v.jsonPrimitive.intOrNull ?: 0) } }.toMap(),
            avoidable = map("avoidable").mapNotNull { (k, v) -> TipKind.entries.find { it.name == k }?.let { it to (v.jsonPrimitive.doubleOrNull ?: 0.0) } }.toMap(),
        )
    }
}

/** Diagram points as a compact block: version, count, then six numbers per point. NaN = missing. */
internal object Points {
    private const val VERSION = 1
    private const val POINT = 6 * 4

    fun write(points: List<TripPoint>): ByteArray {
        val b = ByteBuffer.allocate(8 + points.size * POINT).putInt(VERSION).putInt(points.size)
        for (p in points) b.putFloat(p.t).putFloat(p.distanceM).putFloat(p.speed).putFloat(p.energyPer100Km ?: Float.NaN)
            .putInt(p.limitKmh).putFloat(p.altitude ?: Float.NaN)
        return b.array()
    }

    fun read(data: ByteArray?): List<TripPoint> {
        if (data == null || data.size < 8) return emptyList()
        val b = ByteBuffer.wrap(data)
        if (b.getInt() != VERSION) return emptyList()
        val n = b.getInt()
        if (n < 0 || b.remaining() < n.toLong() * POINT) return emptyList()
        fun f() = b.getFloat()
        fun known() = b.getFloat().takeUnless { it.isNaN() }
        return List(n) { TripPoint(f(), f(), f(), known(), b.getInt(), known()) }
    }
}
