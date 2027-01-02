package com.adasmiles.drive.offroad

import android.content.ContentProvider
import android.content.ContentValues
import android.content.Context
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.Handler
import android.os.HandlerThread
import android.os.ParcelFileDescriptor
import android.os.ProxyFileDescriptorCallback
import android.os.storage.StorageManager
import android.provider.OpenableColumns
import android.system.ErrnoException
import android.system.OsConstants
import android.util.Log
import java.io.FileNotFoundException
import java.io.FileOutputStream
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap

/**
 * Hands a recording to another app as one zip file that is made while it is read. Only for apps the driver has chosen in the share
 * sheet: the provider is not exported, and every address needs a permission of its own. The app must live until the other one has read everything.
 */
internal class RecordingProvider : ContentProvider() {
    override fun onCreate() = true
    override fun getType(uri: Uri) = "application/zip"

    override fun query(uri: Uri, projection: Array<String>?, selection: String?, args: Array<String>?, order: String?): Cursor {
        val zip = zip(uri)
        val columns = (projection ?: COLUMNS).filter { it in COLUMNS }
        return MatrixCursor(columns.toTypedArray(), 1).apply {
            addRow(columns.map { if (it == OpenableColumns.SIZE) zip.size else uri.lastPathSegment })
        }
    }

    override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
        if (mode != "r") throw FileNotFoundException("only for reading")
        val zip = zip(uri)
        // Looks like a file to the other app: it can ask for the size and read from any place.
        try {
            val storage = context!!.getSystemService(StorageManager::class.java)
            return storage.openProxyFileDescriptor(ParcelFileDescriptor.MODE_READ_ONLY, ZipCallback(zip), reader)
        } catch (e: IOException) { Log.w("miles", "zip as a file: $e") } catch (e: RuntimeException) { Log.w("miles", "zip as a file: $e") }
        // From start to end at least.
        return openPipeHelper(uri, getType(uri), null, zip) { out, _, _, _, z ->
            try { FileOutputStream(out.fileDescriptor).use { z!!.writeTo(it) } } catch (e: IOException) { Log.w("miles", "zip: $e") }
        }
    }

    /** After a restart of the app the check sums are counted again. */
    private fun zip(uri: Uri): StoredZip {
        val id = uri.lastPathSegment?.removeSuffix(".zip") ?: throw FileNotFoundException()
        try { return ready.getOrPut(id) { StoredZip.of(RecordingFolders(Recordings.root(context!!)).find(id) ?: throw FileNotFoundException(id)) } }
        catch (e: FileNotFoundException) { throw e } catch (e: IOException) { throw FileNotFoundException(e.message) }
    }

    override fun insert(uri: Uri, values: ContentValues?) = throw UnsupportedOperationException()
    override fun update(uri: Uri, values: ContentValues?, selection: String?, args: Array<String>?) = throw UnsupportedOperationException()
    override fun delete(uri: Uri, selection: String?, args: Array<String>?) = throw UnsupportedOperationException()

    companion object {
        private val COLUMNS = arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE)
        private val reader by lazy { Handler(HandlerThread("miles-share").apply { start() }.looper) }
        /** Recordings that were prepared for sharing, by name of their folder. */
        val ready = ConcurrentHashMap<String, StoredZip>()

        fun authority(context: Context) = "${context.packageName}.recordings"

        fun address(context: Context, id: String): String = Uri.Builder().scheme("content").authority(authority(context)).appendPath("$id.zip").build().toString()
    }
}

/** Answers the system when the other app reads. */
internal class ZipCallback(zip: StoredZip) : ProxyFileDescriptorCallback() {
    private val length = zip.size
    private val reader = zip.open()
    override fun onGetSize() = length
    override fun onRead(offset: Long, size: Int, data: ByteArray): Int = try { reader.read(offset, data, size) } catch (e: IOException) {
        // The recording was deleted in the meantime.
        throw ErrnoException("read", OsConstants.EIO)
    }
    override fun onRelease() = reader.close()
}
