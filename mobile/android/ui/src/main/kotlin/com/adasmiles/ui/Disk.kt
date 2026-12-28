package com.adasmiles.ui

import android.database.sqlite.SQLiteCantOpenDatabaseException
import android.database.sqlite.SQLiteDiskIOException
import android.database.sqlite.SQLiteException
import android.database.sqlite.SQLiteFullException
import android.util.Log
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * Whatever the screens store in the database goes through here. On a full phone the database throws, and what nobody
 * catches ends the app, together with a drive that is just beginning.
 */
class Disk {
    /** Something was not stored, and the driver has not read it yet. */
    val full: StateFlow<Boolean> get() = fullFlow
    private val fullFlow = MutableStateFlow(false)

    fun seen() { fullFlow.value = false }

    /** False if there was no room. Whoever calls keeps what was typed until this returns true. */
    suspend fun write(work: suspend () -> Unit): Boolean = try { work(); true } catch (e: SQLiteException) {
        // Without room for the files beside the database it cannot be read or opened either. Everything else is a mistake of the app.
        if (e !is SQLiteFullException && e !is SQLiteDiskIOException && e !is SQLiteCantOpenDatabaseException) throw e
        Log.e("miles", "not stored: ${e.message}")
        fullFlow.value = true
        false
    }
}
