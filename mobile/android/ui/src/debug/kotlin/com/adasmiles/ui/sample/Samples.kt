package com.adasmiles.ui.sample

import com.adasmiles.contracts.AccidentReport
import com.adasmiles.contracts.AccidentStep
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.DriveState
import com.adasmiles.contracts.Energy
import com.adasmiles.contracts.FillUp
import com.adasmiles.contracts.Limit
import com.adasmiles.contracts.OtherParty
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.RoadUser
import com.adasmiles.contracts.SeenRoadUser
import com.adasmiles.contracts.Settings
import com.adasmiles.contracts.TipKind
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripTotals
import com.adasmiles.ui.Replay
import com.adasmiles.ui.ReplayMoment
import com.adasmiles.ui.welcome.TERMS_VERSION
import java.time.ZoneId
import java.time.ZonedDateTime
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** Believable data for previews and tests: an invented driver around Cologne in autumn. */
object Samples {
    const val ZONE = "Europe/Berlin"
    /** Thursday, 10 December 2026, 17:05. */
    val NOW = millis(2026, 12, 10, 17, 5)

    fun millis(year: Int, month: Int, day: Int, hour: Int, minute: Int) = ZonedDateTime.of(year, month, day, hour, minute, 0, 0, ZoneId.of(ZONE)).toInstant().toEpochMilli()

    /** Somebody who has finished the first start. */
    val settings = Settings(onboardingDone = true, acceptedTermsVersion = TERMS_VERSION)

    val golf = CarProfile(
        id = 1, name = "Volkswagen Golf VII 1.5 TSI", energy = Energy.PETROL, massKg = 1390.0, dragAreaM2 = 0.61, powerKw = 96.0, displacementL = 1.5, officialPer100Km = 5.1,
        learnedFactor = 1.08, pricePerUnit = 1.749, widthM = 1.80, lensToBumperM = 1.72, lensOffsetM = -0.08, plate = "K-AM 1420", odometerKm = 64_310.0, paint = 0,
    )
    val zoe = CarProfile(id = 2, name = "Renault Zoe R110", energy = Energy.ELECTRIC, massKg = 1577.0, dragAreaM2 = 0.75, powerKw = 80.0, displacementL = 0.0, officialPer100Km = 17.2, pricePerUnit = 0.42, widthM = 1.73, plate = "K-AM 77E", paint = 5)

    private fun totals(km: Double, minutes: Double, standing: Double, litres: Double, top: Double, close: Double = 40.0, brakes: Int = 1, speeding: Double = 20.0, night: Double = 0.0, motorway: Double = km * 0.6) = TripTotals(
        distanceM = km * 1000, drivingS = (minutes - standing) * 60, standingS = standing * 60, energy = litres, idleEnergy = standing * 0.012, cost = litres * 1.749, co2Kg = litres * 2.37,
        climbM = km * 4.2, maxSpeed = top / 3.6, hardBrakes = brakes, hardStarts = 0, hardCorners = 0, speedingS = speeding, limitKnownS = minutes * 48, closeFollowingS = close, followingS = minutes * 24,
        nightS = night * 60, coverage = 0.99, motorwayM = motorway * 1000, avoidable = mapOf(TipKind.KEEP_DISTANCE to litres * 0.02, TipKind.LOWER_TOP_SPEED to litres * 0.04), learnedFactor = 1.08,
    )

    private fun trip(id: Long, month: Int, day: Int, hour: Int, minute: Int, from: String, to: String, purpose: TripPurpose, t: TripTotals, business: BusinessDetails = BusinessDetails(), car: Long = 1, year: Int = 2026) =
        millis(year, month, day, hour, minute).let { start ->
            TripRecord(id, car, start, start + ((t.drivingS + t.standingS) * 1000).toLong(), ZONE, t, startPlace = from, endPlace = to, purpose = purpose, business = business, file = "trip-$id")
        }

    val commute = trip(12, 12, 10, 7, 38, "Bonn", "Köln, Deutz", TripPurpose.COMMUTE, totals(29.6, 38.0, 4.6, 2.02, 128.0, close = 150.0, brakes = 3, speeding = 95.0, night = 30.0))
    val trips = listOf(
        commute,
        trip(11, 12, 9, 16, 52, "Köln, Deutz", "Bonn", TripPurpose.COMMUTE, totals(30.1, 47.0, 9.0, 2.21, 117.0)),
        trip(10, 12, 9, 7, 41, "Bonn", "Köln, Deutz", TripPurpose.COMMUTE, totals(29.6, 36.0, 4.0, 1.98, 124.0)),
        trip(9, 12, 6, 14, 10, "Bonn", "Königswinter", TripPurpose.PRIVATE, totals(14.2, 23.0, 2.0, 0.93, 98.0)),
        trip(8, 12, 3, 9, 5, "Köln, Deutz", "Düsseldorf", TripPurpose.BUSINESS, totals(43.8, 44.0, 5.0, 2.96, 139.0), BusinessDetails("Rheinwerk GmbH, Düsseldorf", "Angebot besprechen", "M. Brandt")),
        trip(7, 12, 1, 18, 20, "Bonn", "Siegburg", TripPurpose.OPEN, totals(12.7, 21.0, 3.0, 0.88, 82.0, night = 21.0)),
        trip(6, 11, 28, 11, 2, "Bonn", "Bonn", TripPurpose.PRACTICE, totals(18.3, 41.0, 7.0, 1.24, 71.0), BusinessDetails(partner = "Anna Keller")),
        trip(5, 11, 21, 15, 30, "Bonn", "Bad Honnef", TripPurpose.PRACTICE, totals(22.9, 38.0, 4.0, 1.46, 88.0, night = 9.0), BusinessDetails(partner = "Anna Keller")),
        trip(4, 11, 17, 7, 44, "Bonn", "Köln, Deutz", TripPurpose.COMMUTE, totals(29.5, 41.0, 7.0, 2.06, 121.0)),
        trip(3, 11, 7, 8, 15, "Bonn", "Hamburg", TripPurpose.PRIVATE, totals(452.0, 287.0, 14.0, 31.9, 154.0)),
        trip(2, 10, 30, 13, 0, "Bonn", "Aachen", TripPurpose.BUSINESS, totals(91.4, 68.0, 3.0, 6.1, 141.0), BusinessDetails("Technologiezentrum Aachen", "Messe")),
    )

    val fillUps = listOf(
        FillUp(4, 1, millis(2026, 12, 5, 18, 12), 41.3, 1.729, true, 64_122.0),
        FillUp(3, 1, millis(2026, 11, 14, 9, 40), 20.0, 1.769, false, 63_690.0),
        FillUp(2, 1, millis(2026, 11, 8, 17, 25), 38.6, 1.819, true, 63_402.0),
        FillUp(1, 1, millis(2026, 10, 24, 12, 3), 43.9, 1.759, true, 62_811.0),
    )

    /** The commute second by second: town with traffic lights, motorway, town. */
    private class Ride(val lat: DoubleArray, val lon: DoubleArray, val speed: FloatArray, val way: FloatArray)

    private val ride: Ride by lazy {
        val n = ((commute.totals.drivingS + commute.totals.standingS)).toInt()
        val v = FloatArray(n)
        val way = FloatArray(n + 1)
        val lat = DoubleArray(n + 1).also { it[0] = 50.721 }
        val lon = DoubleArray(n + 1).also { it[0] = 7.086 }
        var now = 0.0
        for (i in 0 until n) {
            val s = i.toDouble() / n
            val town = s < 0.46 || s > 0.60
            val stop = town && (i % 157) in 96..124
            val wanted = when { i > n - 25 || stop -> 0.0; town -> 13.2 + 1.6 * sin(i / 17.0); else -> 31.8 + 3.8 * sin(i / 41.0) + (if (i in n / 2..n / 2 + 60) -11.0 else 0.0) }
            now += (wanted - now).coerceIn(-2.4, 1.3)
            now = max(0.0, now)
            v[i] = now.toFloat()
            val heading = -0.62 + 0.55 * sin(i / 236.0) + 0.33 * sin(i / 97.0 + 1) + if (town) 0.75 * sin((i / 96).toDouble() * 2.1) else 0.0
            lat[i + 1] = lat[i] + now * cos(heading) / 111_195
            lon[i + 1] = lon[i] + now * sin(heading) / 111_195 / cos(50.8 * Math.PI / 180)
            way[i + 1] = way[i] + now.toFloat()
        }
        Ride(lat, lon, v, way)
    }

    val points: List<TripPoint> by lazy {
        val r = ride
        val scale = commute.totals.distanceM.toFloat() / r.way.last()
        (0 until r.speed.size step 8).map { i ->
            val v = r.speed[i]
            val a = (r.speed[min(i + 4, r.speed.size - 1)] - r.speed[max(i - 4, 0)]) / 8
            val town = v < 20
            TripPoint(
                i.toFloat(), r.way[i] * scale, v, if (v < 1.5f) null else max(0f, 3.1f + v * v * 0.0032f + a * 14f + 9f / v), if (i < 60) 0 else if (town) 50 else if (i in r.speed.size / 2..r.speed.size / 2 + 60) 80 else 120,
                62f + 14f * sin(i / 300f) + 5f * sin(i / 90f),
            )
        }
    }

    val replay = object : Replay {
        override val length = ride.speed.size.toDouble()
        override val moments = listOf(ReplayMoment(312.0, AlertKind.TOO_CLOSE), ReplayMoment(790.0, AlertKind.SPEEDING), ReplayMoment(1148.0, AlertKind.CLOSING_IN), ReplayMoment(1720.0, AlertKind.TOO_CLOSE))
        override fun reading(seconds: Double): Reading? {
            val i = seconds.toInt()
            if (i !in ride.speed.indices) return null
            val alert = moments.find { seconds >= it.seconds && seconds < it.seconds + 4 }
            val gap = if (alert?.kind == AlertKind.CLOSING_IN) 24f else 58f
            return following.copy(
                time = seconds, speed = ride.speed[i], latitude = ride.lat[i], longitude = ride.lon[i], limit = if (ride.speed[i] < 20) Limit.Kmh(50, false) else Limit.Kmh(120, false),
                leadDistance = gap, headway = gap / max(0.1f, ride.speed[i]),
                alert = if (alert == null) Alert.None else Alert(alert.kind, if (alert.kind == AlertKind.CLOSING_IN) AlertLevel.CRITICAL else AlertLevel.CAUTION, alert.seconds.toLong(), 1),
            )
        }
        override fun close() = Unit
    }

    // After an accident

    private const val HOUR = 3_600_000L
    /** Everything is there. */
    val accident = AccidentReport(
        id = 1, timeMillis = NOW - 40 * 60_000, zoneId = ZONE, lat = 50.93841, lon = 6.98217, place = "Deutzer Freiheit 14, 50679 Köln",
        ownDriver = "Eva Muster", ownCar = golf.name, ownPlate = golf.plate, ownInsurer = "Beispiel Versicherung",
        other = listOf(OtherParty("Peter Beispiel", "Musterweg 3, 53111 Bonn", "0170 0000000", "BN-XY 123", "Ford Transit", "Muster Versicherung", "KH 000 111 222")),
        witnesses = "Anna Probe, 0171 0000000", policeStation = "Wache Deutz, Frau Beispiel", policeNumber = "261210-1705-044", injured = false,
        whatHappened = "Ich fuhr auf der Deutzer Freiheit geradeaus. Der Transporter kam von rechts aus einer Ausfahrt.", ownDamage = "Kotflügel rechts vorn, Scheinwerfer",
        photos = listOf("1.jpg", "2.jpg", "3.jpg", "4.jpg"), done = setOf(AccidentStep.SAFE, AccidentStep.POLICE),
    )
    val accidents = listOf(
        accident.copy(ownDriver = "", ownInsurer = "", other = listOf(accident.other.single().copy(insurer = "", policyNumber = "")), witnesses = "", policeStation = "", policeNumber = "", whatHappened = "", ownDamage = ""),
        accident.copy(id = 2, timeMillis = NOW - 4100 * HOUR, place = "A 3, Richtung Frankfurt, km 41,5", done = AccidentStep.entries.toSet()),
        AccidentReport(id = 3, timeMillis = NOW - 9000 * HOUR, zoneId = ZONE),
    )

    // Moments of a drive

    /** Motorway behind another car, everything known. */
    val following = Reading(
        time = 1200.0, speed = 118 / 3.6f, slope = 0.004f, gpsOk = true, latitude = 50.85, longitude = 7.02, altitude = 58f, heading = 5.8f, gpsAccuracy = 3.5f, calibration = 1f, calibrated = true,
        poseHeight = 1.24f, posePitch = -0.031f, poseYaw = 0.012f, poseRoll = 0.004f, laneOffset = 0.1f, laneWidth = 3.6f, limit = Limit.Kmh(120, false),
        leadDistance = 58f, leadRelativeSpeed = -0.6f, leadReliable = true, headway = 1.8f, fps = 14.6f, latencyMs = 74f, tier = 2,
        roadUsers = listOf(
            SeenRoadUser(1, RoadUser.CAR, 58f, 0.2f, -0.6f, reliable = true, inPath = true, left = 0.475f, top = 0.49f, rightEdge = 0.535f, bottom = 0.555f),
            SeenRoadUser(2, RoadUser.TRUCK, 34f, 3.7f, -9f, reliable = true, inPath = false, left = 0.60f, top = 0.41f, rightEdge = 0.78f, bottom = 0.60f),
            SeenRoadUser(3, RoadUser.CAR, 96f, -3.4f, 4f, reliable = false, inPath = false, left = 0.43f, top = 0.495f, rightEdge = 0.455f, bottom = 0.525f),
        ),
    )
    val driving = DriveState(DrivePhase.DRIVING, following, TripTotals(distanceM = 18_400.0, drivingS = 1180.0, standingS = 130.0, energy = 1.27, cost = 2.22), energyNow = 5.8)
    fun with(kind: AlertKind, level: AlertLevel, from: Reading = following) = driving.copy(reading = from.copy(alert = Alert(kind, level, 1, 1)))
}
