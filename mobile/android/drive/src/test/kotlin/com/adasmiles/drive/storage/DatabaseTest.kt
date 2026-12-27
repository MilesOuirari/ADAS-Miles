package com.adasmiles.drive.storage

import android.content.Context
import android.database.sqlite.SQLiteConstraintException
import android.database.sqlite.SQLiteDatabase
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import kotlinx.coroutines.runBlocking
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File

@RunWith(AndroidJUnit4::class)
class DatabaseTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val row = LogbookRow(1, 1, 1, 100, 200, "content", "", "hash")

    /** Exported by the build; one file per version that was ever released. */
    private val schemas = File(System.getProperty("miles.schemas")!!, MilesDatabase::class.java.name)
    private fun schema(version: Int) = Json.parseToJsonElement(File(schemas, "$version.json").readText()).jsonObject["database"]!!.jsonObject

    @Test fun `the schema of this version is exported`() {
        assertEquals("$version", schema(MilesDatabase.VERSION)["version"]!!.jsonPrimitive.content)
    }
    private val version = MilesDatabase.VERSION

    /** Builds each old version from its schema with one row per table and lets Room bring it up to date. */
    @Test fun `every released version can be updated without loss`() {
        for (old in 1..version) {
            val name = "old$old.db"
            val file = context.getDatabasePath(name).apply { parentFile!!.mkdirs() }
            val schema = schema(old)
            val tables = schema["entities"]!!.jsonArray.map { it.jsonObject }
            SQLiteDatabase.openOrCreateDatabase(file, null).use { db ->
                for (t in tables) {
                    val table = t["tableName"]!!.jsonPrimitive.content
                    db.execSQL(t["createSql"]!!.jsonPrimitive.content.replace("\${TABLE_NAME}", table))
                    t["indices"]?.jsonArray?.forEach { db.execSQL(it.jsonObject["createSql"]!!.jsonPrimitive.content.replace("\${TABLE_NAME}", table)) }
                    val columns = t["fields"]!!.jsonArray.map { it.jsonObject }
                    val values = columns.map { c ->
                        when (c["affinity"]!!.jsonPrimitive.content) { "INTEGER" -> "1"; "REAL" -> "1.5"; "BLOB" -> "x'00'"; else -> "'x'" }
                    }
                    db.execSQL("INSERT INTO $table (${columns.joinToString { "`${it["columnName"]!!.jsonPrimitive.content}`" }}) VALUES (${values.joinToString()})")
                }
                schema["setupQueries"]!!.jsonArray.forEach { db.execSQL(it.jsonPrimitive.content) }
                db.version = old
            }
            val db = MilesDatabase.open(context, name)
            // Opening checks the structure against the entities and throws on any difference.
            for (t in tables.map { it["tableName"]!!.jsonPrimitive.content }) db.openHelper.writableDatabase.query("SELECT COUNT(*) FROM $t").use {
                it.moveToFirst(); assertEquals("$t from version $old", 1, it.getInt(0))
            }
            db.close()
        }
    }

    @Test fun `the logbook can only grow`() = runBlocking {
        val db = MilesDatabase.open(context, "log.db")
        db.logbook().add(row)
        val sql = db.openHelper.writableDatabase
        for (bad in listOf("UPDATE logbook SET content = 'other'", "DELETE FROM logbook", "UPDATE logbook SET hash = '' WHERE sequence = 1")) {
            assertThrows(bad, SQLiteConstraintException::class.java) { sql.execSQL(bad) }
        }
        assertThrows("same number twice", SQLiteConstraintException::class.java) { runBlocking { db.logbook().add(row.copy(content = "x")) } }
        assertEquals(listOf(row), db.logbook().all())
        db.close()
        // Also after the next start, and for somebody who opens the file with the usual ways of the app.
        val again = MilesDatabase.open(context, "log.db")
        assertThrows(SQLiteConstraintException::class.java) { again.openHelper.writableDatabase.execSQL("DELETE FROM logbook") }
        assertTrue(again.logbook().all().size == 1)
        again.close()
    }
}
