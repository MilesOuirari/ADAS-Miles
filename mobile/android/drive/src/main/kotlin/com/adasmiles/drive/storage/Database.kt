package com.adasmiles.drive.storage

import android.content.Context
import androidx.room.ColumnInfo
import androidx.room.Dao
import androidx.room.Database
import androidx.room.Entity
import androidx.room.Index
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.PrimaryKey
import androidx.room.Query
import androidx.room.Room
import androidx.room.RoomDatabase
import androidx.room.Transaction
import androidx.room.Update
import androidx.room.Upsert
import androidx.room.migration.Migration
import androidx.sqlite.db.SupportSQLiteDatabase
import kotlinx.coroutines.flow.Flow

@Entity(tableName = "cars")
internal data class CarRow(
    @PrimaryKey(autoGenerate = true) val id: Long,
    val name: String, val energy: String,
    val massKg: Double, val dragAreaM2: Double, val powerKw: Double, val displacementL: Double,
    val officialPer100Km: Double?, val learnedFactor: Double, val pricePerUnit: Double,
    val widthM: Double, val lensToBumperM: Double, val lensOffsetM: Double,
    val plate: String, val odometerKm: Double?, val paint: Int,
    /** When the driver chose this car; the latest one is active. [REMOVED] = he deleted it, but it still has trips. */
    @ColumnInfo(defaultValue = "0") val chosenMillis: Long,
) {
    companion object { const val REMOVED = -1L }
}

@Entity(tableName = "fill_ups", indices = [Index("carId")])
internal data class FillUpRow(
    @PrimaryKey(autoGenerate = true) val id: Long,
    val carId: Long, val timeMillis: Long, val amount: Double, val pricePerUnit: Double,
    val full: Boolean, val odometerKm: Double?,
)

@Entity(tableName = "trips", indices = [Index("startMillis"), Index("carId")])
internal data class TripRow(
    @PrimaryKey(autoGenerate = true) val id: Long,
    val carId: Long, val startMillis: Long, val endMillis: Long, val zoneId: String,
    /** TripTotals as JSON: it grows with the app and is never searched. */
    val totals: String,
    val startLat: Double?, val startLon: Double?, val endLat: Double?, val endLon: Double?,
    val startPlace: String, val endPlace: String,
    val odometerStartKm: Double?, val odometerEndKm: Double?,
    val purpose: String,
    val destination: String, val reason: String, val partner: String, val detour: String,
    val note: String,
    val file: String?, val demo: Boolean,
    /** Still being driven. Found at the next start only if the app was killed. */
    val open: Boolean,
)

/** Diagram data of a trip, packed; separate because lists of trips never need it. */
@Entity(tableName = "trip_points")
internal class TripPointsRow(@PrimaryKey val tripId: Long, val data: ByteArray)

/**
 * Logbook: rows are only ever added. The database itself refuses changes, see [Guard].
 * Car and start are repeated here so the logbook stays complete after a trip was deleted.
 */
@Entity(tableName = "logbook", indices = [Index("carId", "startMillis"), Index("tripId")])
internal data class LogbookRow(
    @PrimaryKey val sequence: Long,
    val tripId: Long, val carId: Long, val startMillis: Long,
    val writtenMillis: Long, val content: String, val previousHash: String, val hash: String,
)

@Entity(tableName = "incidents")
internal data class IncidentRow(
    @PrimaryKey(autoGenerate = true) val id: Long,
    val timeMillis: Long, val file: String, val seconds: Double, val kept: Boolean,
)

@Dao
internal interface CarDao {
    @Query("SELECT * FROM cars WHERE chosenMillis != ${CarRow.REMOVED} ORDER BY id") fun all(): Flow<List<CarRow>>
    @Query("SELECT * FROM cars WHERE chosenMillis = ${CarRow.REMOVED} ORDER BY id") fun removed(): Flow<List<CarRow>>
    @Query("SELECT * FROM cars WHERE chosenMillis != ${CarRow.REMOVED} ORDER BY chosenMillis DESC, id LIMIT 1") fun active(): Flow<CarRow?>
    @Query("SELECT * FROM cars WHERE id = :id") suspend fun get(id: Long): CarRow?
    @Upsert suspend fun put(car: CarRow): Long
    @Query("DELETE FROM cars WHERE id = :id") suspend fun delete(id: Long)
    @Query("UPDATE cars SET chosenMillis = ${CarRow.REMOVED} WHERE id = :id") suspend fun remove(id: Long)
    /** Deleted cars whose last trip is gone too. */
    @Query("DELETE FROM cars WHERE chosenMillis = ${CarRow.REMOVED} AND id NOT IN (SELECT carId FROM trips)") suspend fun forgetRemoved()
    @Query("UPDATE cars SET chosenMillis = 1 + MAX(:now, (SELECT MAX(chosenMillis) FROM cars)) WHERE id = :id")
    suspend fun choose(id: Long, now: Long)
    @Query("UPDATE cars SET odometerKm = :km WHERE id = :id") suspend fun setOdometer(id: Long, km: Double)
    @Query("UPDATE cars SET learnedFactor = :factor WHERE id = :id") suspend fun setLearned(id: Long, factor: Double)
    @Query("UPDATE cars SET pricePerUnit = :price WHERE id = :id") suspend fun setPrice(id: Long, price: Double)

    @Query("SELECT * FROM fill_ups WHERE carId = :carId ORDER BY timeMillis DESC, id DESC") fun fillUps(carId: Long): Flow<List<FillUpRow>>
    @Query("SELECT * FROM fill_ups WHERE carId = :carId ORDER BY timeMillis, id") suspend fun fillUpsNow(carId: Long): List<FillUpRow>
    @Query("SELECT * FROM fill_ups WHERE id = :id") suspend fun fillUp(id: Long): FillUpRow?
    @Upsert suspend fun put(fillUp: FillUpRow): Long
    @Query("DELETE FROM fill_ups WHERE id = :id") suspend fun deleteFillUp(id: Long)
    @Query("DELETE FROM fill_ups WHERE carId = :carId") suspend fun deleteFillUps(carId: Long)

    /** All of [work] or, if the phone is full halfway, nothing. */
    @Transaction suspend fun whole(work: suspend () -> Unit) = work()
}

@Dao
internal interface TripDao {
    @Query("SELECT * FROM trips WHERE open = 0 ORDER BY startMillis DESC, id DESC") fun all(): Flow<List<TripRow>>
    @Query("SELECT * FROM trips WHERE id = :id AND open = 0") fun watch(id: Long): Flow<TripRow?>
    @Query("SELECT * FROM trips WHERE id = :id") suspend fun get(id: Long): TripRow?
    @Query("SELECT * FROM trips WHERE open = 1") suspend fun unfinished(): List<TripRow>
    @Query("SELECT * FROM trips WHERE open = 0 AND demo = 1") suspend fun demos(): List<TripRow>
    @Query("SELECT * FROM trips WHERE open = 0 AND demo = 0 AND carId = :carId ORDER BY startMillis") suspend fun ofCar(carId: Long): List<TripRow>
    @Query("SELECT EXISTS(SELECT 1 FROM trips WHERE demo = 0 AND carId = :carId)") suspend fun hasTrips(carId: Long): Boolean
    @Query("SELECT MAX(endMillis) FROM trips WHERE open = 0 AND demo = 0 AND carId = :carId AND endMillis <= :before")
    suspend fun lastEnd(carId: Long, before: Long): Long?
    @Query("SELECT * FROM trips WHERE file IS NOT NULL AND endMillis < :before AND open = 0") suspend fun withFileBefore(before: Long): List<TripRow>
    @Query("SELECT file FROM trips WHERE file IS NOT NULL") suspend fun files(): List<String>
    @Query("""SELECT * FROM trips WHERE open = 0 AND demo = 0 AND endMillis > :after AND
        ((startPlace = '' AND startLat IS NOT NULL) OR (endPlace = '' AND endLat IS NOT NULL)) ORDER BY startMillis DESC LIMIT :max""")
    suspend fun withoutPlace(after: Long, max: Int): List<TripRow>
    @Query("SELECT id FROM trips WHERE open = 0 AND demo = 0 AND id NOT IN (SELECT tripId FROM logbook) ORDER BY startMillis")
    suspend fun withoutLogbook(): List<Long>
    @Insert suspend fun add(trip: TripRow): Long
    /** Returns 0 if the trip no longer exists. */
    @Update suspend fun change(trip: TripRow): Int
    @Query("DELETE FROM trips WHERE id = :id") suspend fun delete(id: Long)
    @Query("DELETE FROM trips") suspend fun deleteAll()

    @Insert(onConflict = OnConflictStrategy.REPLACE) suspend fun putPoints(points: TripPointsRow)
    @Query("SELECT data FROM trip_points WHERE tripId = :id") suspend fun points(id: Long): ByteArray?
    @Query("DELETE FROM trip_points WHERE tripId = :id") suspend fun deletePoints(id: Long)
    @Query("DELETE FROM trip_points") suspend fun deleteAllPoints()
}

@Dao
internal interface LogbookDao {
    @Insert suspend fun add(row: LogbookRow)
    @Query("SELECT * FROM logbook ORDER BY sequence DESC LIMIT 1") suspend fun last(): LogbookRow?
    @Query("SELECT * FROM logbook ORDER BY sequence") suspend fun all(): List<LogbookRow>
    @Query("SELECT * FROM logbook WHERE tripId = :tripId ORDER BY sequence DESC LIMIT 1") suspend fun latest(tripId: Long): LogbookRow?
    @Query("SELECT * FROM logbook WHERE sequence IN (SELECT MAX(sequence) FROM logbook GROUP BY tripId) ORDER BY startMillis") fun latest(): Flow<List<LogbookRow>>
}

@Dao
internal interface IncidentDao {
    @Query("SELECT * FROM incidents ORDER BY timeMillis DESC, id DESC") fun all(): Flow<List<IncidentRow>>
    @Query("SELECT * FROM incidents WHERE id = :id") suspend fun get(id: Long): IncidentRow?
    @Query("SELECT * FROM incidents WHERE kept = 0 AND timeMillis < :before") suspend fun oldBefore(before: Long): List<IncidentRow>
    @Query("SELECT file FROM incidents") suspend fun files(): List<String>
    @Insert suspend fun add(row: IncidentRow): Long
    @Query("UPDATE incidents SET kept = :kept WHERE id = :id") suspend fun keep(id: Long, kept: Boolean)
    @Query("DELETE FROM incidents WHERE id = :id") suspend fun delete(id: Long)
    @Query("DELETE FROM incidents") suspend fun deleteAll()
}

@Database(
    entities = [CarRow::class, FillUpRow::class, TripRow::class, TripPointsRow::class, LogbookRow::class, IncidentRow::class],
    version = MilesDatabase.VERSION, exportSchema = true,
)
internal abstract class MilesDatabase : RoomDatabase() {
    abstract fun cars(): CarDao
    abstract fun trips(): TripDao
    abstract fun logbook(): LogbookDao
    abstract fun incidents(): IncidentDao

    companion object {
        const val VERSION = 1

        /** One entry for every step from an older version; trips and logbook must survive updates. */
        val MIGRATIONS = arrayOf<Migration>()

        fun open(context: Context, name: String? = "miles.db"): MilesDatabase {
            val builder = if (name == null) Room.inMemoryDatabaseBuilder(context, MilesDatabase::class.java)
            else Room.databaseBuilder(context, MilesDatabase::class.java, name)
            return builder.addMigrations(*MIGRATIONS).addCallback(Guard).build()
        }
    }
}

/** Makes the logbook append-only within the database, so no mistake in the app can change it. */
internal object Guard : RoomDatabase.Callback() {
    override fun onOpen(db: SupportSQLiteDatabase) = on(db)

    fun on(db: SupportSQLiteDatabase) {
        for (action in listOf("UPDATE", "DELETE")) db.execSQL(
            "CREATE TRIGGER IF NOT EXISTS logbook_no_${action.lowercase()} BEFORE $action ON logbook " +
                "BEGIN SELECT RAISE(ABORT, 'the logbook can only grow'); END",
        )
    }

    /** Only for deleting all data at the wish of the driver. */
    fun off(db: SupportSQLiteDatabase) {
        for (action in listOf("update", "delete")) db.execSQL("DROP TRIGGER IF EXISTS logbook_no_$action")
    }
}
