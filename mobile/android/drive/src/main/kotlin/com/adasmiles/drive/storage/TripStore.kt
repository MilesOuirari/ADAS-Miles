package com.adasmiles.drive.storage

import android.content.Context
import android.database.sqlite.SQLiteException
import android.util.Log
import androidx.room.withTransaction
import com.adasmiles.contracts.BusinessDetails
import com.adasmiles.contracts.CarProfile
import com.adasmiles.contracts.ExportFormat
import com.adasmiles.contracts.LogbookTrip
import com.adasmiles.contracts.TripPoint
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.contracts.TripRepository
import com.adasmiles.contracts.TripTotals
import com.adasmiles.drive.R
import com.adasmiles.trip.Logbook
import com.adasmiles.trip.facts
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File
import java.time.Instant
import java.time.ZoneId

/** Copies a recording for sharing; without places if `keepPlaces` is false. */
internal typealias ReplayExport = (from: String, to: String, keepPlaces: Boolean) -> Boolean

/** Trips, their recordings and the logbook. */
internal class TripStore(
    private val context: Context,
    private val db: MilesDatabase,
    private val files: TripFiles,
    private val places: Places,
    private val replayExport: ReplayExport,
    private val clock: () -> Long = System::currentTimeMillis,
) : TripRepository {
    /** What else tells where the driver was. */
    @Volatile var alsoDelete: () -> Unit = {}
    private val dao = db.trips()
    private val book = db.logbook()
    /** One export at a time: two with the same name would write into one file. */
    private val exporting = Mutex()
    /** A drive may begin while the start of the app still tidies up. */
    private val housekeeping = Mutex()
    @Volatile private var current: Long? = null

    override val trips: Flow<List<TripRecord>> = dao.all().map { list -> list.map(::record) }.flowOn(Dispatchers.IO)
    override val logbook: Flow<List<LogbookTrip>> = book.latest().map { rows -> rows.mapNotNull { it.trip() } }.flowOn(Dispatchers.IO)
    override fun trip(id: Long): Flow<TripRecord?> = dao.watch(id).map { it?.let(::record) }.flowOn(Dispatchers.IO)
    override suspend fun points(id: Long): List<TripPoint> = Points.read(dao.points(id))

    /** The screens get a path that really exists, or null. */
    private fun record(row: TripRow) = row.toRecord().copy(file = files.find(row.file)?.path)

    // While driving

    /** How long the car has stood before `startMillis`: a warm engine needs less fuel. Null = unknown. */
    suspend fun restHours(carId: Long, startMillis: Long): Double? =
        dao.lastEnd(carId, startMillis)?.let { (startMillis - it) / 3600_000.0 }

    suspend fun begin(trip: TripRecord): Long = housekeeping.withLock { dao.add(trip.toRow(open = true)).also { current = it } }

    /** False if the trip was deleted in the meantime. */
    suspend fun save(trip: TripRecord, points: List<TripPoint>, open: Boolean): Boolean = db.withTransaction {
        if (dao.change(trip.toRow(open)) == 0) return@withTransaction false
        dao.putPoints(TripPointsRow(trip.id, Points.write(points)))
        if (!open) trip.odometerEndKm?.let { db.cars().setOdometer(trip.carId, it) }
        true
    }.also { if (!open) current = null }

    suspend fun discard(id: Long) { remove(id, dao.get(id)?.file); current = null }

    /** Only the latest demo is kept: it shows what a trip looks like, it is none. Null on a full phone: the demo ends all the same. */
    suspend fun saveDemo(trip: TripRecord, points: List<TripPoint>): Long? = try {
        db.withTransaction {
            dao.demos().forEach { remove(it.id, it.file) }
            dao.add(trip.toRow()).also { dao.putPoints(TripPointsRow(it, Points.write(points))) }
        }
    } catch (e: SQLiteException) { Log.e("miles", "demo: ${e.message}"); null }

    // After driving

    /** The driver does not want places to be stored: the recording keeps only the way relative to its start. */
    suspend fun forgetPlaces(file: String?) = withContext(Dispatchers.IO) {
        val original = files.find(file) ?: return@withContext
        val copy = File(original.path + ".part")
        if (!replayExport(original.path, copy.path, false) || !copy.renameTo(original)) {
            Log.e("miles", "recording without places failed, it is deleted")
            copy.delete()
            original.delete()
        }
    }

    /** Looks up the addresses if wanted and writes the logbook. */
    suspend fun complete(id: Long, savePlaces: Boolean) {
        if (savePlaces) findPlaces(id)
        writeLogbook(id)
    }

    private suspend fun findPlaces(id: Long) {
        val row = dao.get(id) ?: return
        val start = if (row.startPlace.isEmpty()) place(row.startLat, row.startLon) else null
        val end = if (row.endPlace.isEmpty()) place(row.endLat, row.endLon) else null
        if (start == null && end == null) return
        db.withTransaction {
            // Read again: the driver may have edited the trip while the address was looked up.
            val now = dao.get(id) ?: return@withTransaction
            dao.change(now.copy(startPlace = start ?: now.startPlace, endPlace = end ?: now.endPlace))
        }
    }

    private suspend fun place(lat: Double?, lon: Double?) = if (lat == null || lon == null) null else places.name(lat, lon)

    /** Adds a version if there is something new to say about the trip. */
    private suspend fun writeLogbook(id: Long) = db.withTransaction {
        val row = dao.get(id) ?: return@withTransaction
        if (row.demo || row.open) return@withTransaction
        val before = book.latest(id)
        // Name and plate stay as they were: the car may have been renamed or deleted since.
        val car = before?.car() ?: db.cars().get(row.carId)?.toProfile() ?: CarProfile(id = row.carId)
        val e = Logbook.append(book.last()?.toEntry(), row.toRecord(), car, clock())
        if (e.content == before?.content) return@withTransaction
        book.add(LogbookRow(e.sequence, e.tripId, row.carId, row.startMillis, e.writtenMillis, e.content, e.previousHash, e.hash))
    }

    /**
     * At the start of the app: trips cut off by a crash or an empty battery are closed with
     * what was saved last, forgotten steps are done and old recordings are removed.
     */
    suspend fun tidy(keepReplayDays: Int, savePlaces: Boolean) {
        // After a crash a drive goes on while this runs: its trip is not one of those that were cut off.
        for (row in housekeeping.withLock { dao.unfinished().filter { it.id != current } }) {
            val trip = row.toRecord()
            if (trip.totals.distanceM < MIN_DISTANCE_M) remove(row.id, row.file)
            else {
                if (!savePlaces) forgetPlaces(row.file)
                save(trip.copy(file = files.find(row.file)?.name), points(row.id), open = false)
            }
        }
        if (keepReplayDays > 0) for (row in dao.withFileBefore(clock() - keepReplayDays * DAY_MS)) {
            files.delete(row.file)
            dao.get(row.id)?.let { dao.change(it.copy(file = null)) }
        }
        housekeeping.withLock { files.sweep(dao.files()) }
        SharedFiles.sweep(context, clock())
        val waiting = if (savePlaces) dao.withoutPlace(clock() - PLACES_DAYS * DAY_MS, PLACES_PER_START).map { it.id } else emptyList()
        for (id in waiting) { findPlaces(id); writeLogbook(id) }
        for (id in dao.withoutLogbook()) writeLogbook(id)
    }

    // At the wish of the driver

    override suspend fun edit(id: Long, purpose: TripPurpose, business: BusinessDetails, note: String) = db.withTransaction {
        val row = dao.get(id) ?: return@withTransaction
        val new = row.copy(
            purpose = purpose.name, destination = business.destination, reason = business.reason,
            partner = business.partner, detour = business.detour, note = note,
        )
        if (new == row) return@withTransaction
        dao.change(new)
        writeLogbook(id)
    }

    /** Removes the trip with recording and diagrams. Its line in the logbook stays, as the tax office demands. */
    override suspend fun delete(id: Long) { dao.get(id)?.let { remove(id, it.file) } }

    /** Everything including the logbook. */
    override suspend fun deleteAll() {
        db.withTransaction {
            val sql = db.openHelper.writableDatabase
            Guard.off(sql)
            sql.execSQL("DELETE FROM logbook")
            Guard.on(sql)
            dao.deleteAll()
            dao.deleteAllPoints()
            db.cars().forgetRemoved()
        }
        withContext(Dispatchers.IO) {
            files.deleteAll()
            alsoDelete()
            SharedFiles.clear(context)
        }
    }

    private suspend fun remove(id: Long, file: String?) {
        db.withTransaction { dao.delete(id); dao.deletePoints(id); db.cars().forgetRemoved() }
        withContext(Dispatchers.IO) { files.delete(file) }
    }

    // Files for other apps

    override suspend fun exportLogbook(carId: Long, fromMillis: Long, toMillis: Long, format: ExportFormat): String? = export {
        val all = book.all()
        val damaged = Logbook.firstDamaged(all.map { it.toEntry() })
        val rows = all.filter { it.carId == carId && it.startMillis in fromMillis..toMillis }
        val zone = ZoneId.systemDefault()
        fun day(millis: Long) = Instant.ofEpochMilli(millis).atZone(zone).toLocalDate()
        val name = "${context.getString(R.string.logbook_file)}_${day(fromMillis)}_${day(toMillis)}.${format.name.lowercase()}"
        val file = File(SharedFiles.folder(context), name)
        when (format) {
            ExportFormat.CSV -> file.writeText(Logbook.csv(rows.map { it.toEntry() }, context.resources.getBoolean(R.bool.logbook_german)))
            ExportFormat.PDF -> {
                val car = db.cars().get(carId)?.toProfile() ?: rows.lastOrNull()?.car() ?: CarProfile(id = carId)
                val sheet = LogbookText(context).sheet(rows.map { it.toEntry() }, car, day(fromMillis), day(toMillis), damaged, clock())
                file.outputStream().use { LogbookPdf().write(sheet, it) }
            }
        }
        file
    }

    override suspend fun shareReplay(id: Long, keepPlaces: Boolean): String? = export {
        val source = files.find(dao.get(id)?.file) ?: return@export null
        // No date in the name: it would give away what was just removed.
        val target = File(SharedFiles.folder(context), "${context.getString(R.string.replay_file)}-$id.miles")
        target.delete()
        target.takeIf { replayExport(source.path, it.path, keepPlaces) && it.length() > 0 }
    }

    private suspend fun export(write: suspend () -> File?): String? = withContext(Dispatchers.IO) {
        exporting.withLock {
            try { write()?.let { SharedFiles.address(context, it) } } catch (e: Exception) {
                Log.e("miles", "export failed: ${e.javaClass.simpleName}")
                null
            }
        }
    }

    private fun LogbookRow.car() = toEntry().facts?.let { CarProfile(id = carId, name = it.carName, plate = it.plate) }

    /** Null if the entry is damaged. */
    private fun LogbookRow.trip() = toEntry().facts?.let {
        LogbookTrip(
            TripRecord(
                tripId, carId, startMillis, it.end.toInstant().toEpochMilli(), it.start.offset.id, TripTotals(distanceM = it.distanceKm * 1000), startPlace = it.startPlace, endPlace = it.endPlace,
                odometerStartKm = it.odometerStartKm, odometerEndKm = it.odometerEndKm, purpose = it.purpose, business = it.business, note = it.note,
            ),
            CarProfile(id = carId, name = it.carName, plate = it.plate),
        )
    }

    companion object {
        /** Shorter ones are started by mistake or move the car within the yard. */
        const val MIN_DISTANCE_M = 100.0
        private const val DAY_MS = 24 * 3600_000L
        private const val PLACES_DAYS = 30
        private const val PLACES_PER_START = 10
    }
}
