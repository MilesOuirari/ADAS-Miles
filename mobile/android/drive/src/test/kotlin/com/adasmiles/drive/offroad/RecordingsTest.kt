package com.adasmiles.drive.offroad

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.drive.storage.forgetSharedFolders
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import java.io.File
import java.io.FileNotFoundException
import java.util.zip.ZipFile
import java.util.zip.ZipInputStream
import kotlin.random.Random

@RunWith(AndroidJUnit4::class)
class RecordingsTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val root = Recordings.root(context)
    private var free = 50_000_000_000
    private val drive = FakeDrive(root, freeBytes = { free })
    private val recordings = Recordings(context, drive.folders)

    @Before fun fresh() { forgetSharedFolders(); RecordingProvider.ready.clear() }
    @After fun tidy() { drive.recorder.close(); root.deleteRecursively() }

    private fun record(seconds: Double): File {
        val before = root.list().orEmpty().toSet()
        drive.start()
        drive.run(seconds)
        drive.recorder.stop()
        FakeDrive.until("the recording has ended") { Thread.getAllStackTraces().keys.none { it.name == "miles-recorder" } }
        return File(root, (root.list()!!.toSet() - before).single())
    }

    @Test fun `the list follows what happens`() = runBlocking {
        assertEquals(0, recordings.all.first().size)
        val a = record(3.0)
        drive.seconds += 100
        val b = record(2.0)
        val list = recordings.all.first()
        assertEquals("newest first", listOf(b.name to 2, a.name to 3), list.map { it.id to it.seconds })
        assertEquals(a.listFiles()!!.sumOf { it.length() }, list[1].bytes)
        assertEquals(FakeDrive.WALL, list[1].timeMillis)
        drive.seconds += 100
        drive.start()
        drive.run(1.0)
        assertEquals("one that runs is not there yet", 2, recordings.all.first().size)
        drive.recorder.stop()
        withTimeout(5000) { recordings.all.first { it.size == 3 } }
        recordings.delete(a.name)
        assertFalse(a.exists())
        assertEquals(2, recordings.all.first().size)
        recordings.delete("../" + context.noBackupFilesDir.name)
        recordings.delete(""); recordings.delete(".."); recordings.delete(".")
        assertEquals(2, recordings.all.first().size)
        recordings.deleteAll()
        assertEquals(0, root.list()!!.size)
    }

    @Test fun `deleting everything ends the one that runs`() = runBlocking {
        drive.start()
        drive.run(1.0)
        recordings.deleteAll()
        assertEquals(0, root.list()!!.size)
        assertTrue(drive.encoders.single().closed)
        drive.run(1.0, wait = false)
        assertEquals(0, root.list()!!.size)
    }

    @Test fun `folders that a crash left behind`() = runBlocking {
        val whole = record(3.0)
        File(root, "2026-01-02_030405Z").mkdirs()
        File(root, ".gone-2026-01-02_030406Z").apply { mkdirs(); File(this, "accel.csv").writeText("x") }
        // The note is lost, the last lines too.
        val torn = File(root, "2026-01-02_030407Z")
        whole.copyRecursively(torn)
        File(torn, "info.json").writeText("{ \"form")
        File(torn, "frames.csv").appendText("5003.5,0.008,0.0165,0,60\n5003.6,0.0")
        val list = recordings.all.first()
        assertEquals(listOf(whole.name, torn.name), list.map { it.id })
        assertEquals(3, list[1].seconds)
        assertEquals(1_767_323_047_000, list[1].timeMillis)
        assertEquals("the line of a picture that is not there has gone", File(whole, "frames.csv").readText(), File(torn, "frames.csv").readText())
        assertEquals("killed", RecordingNote.read(torn)!!.end)
        assertEquals(setOf(whole.name, torn.name), root.list()!!.toSet())
    }

    private fun check(zip: File, folder: File) = ZipFile(zip).use { z ->
        assertEquals(folder.list()!!.map { "${folder.name}/$it" }.toSet(), z.entries().toList().map { it.name }.toSet())
        for (e in z.entries()) assertArrayEquals(e.name, File(folder.parentFile, e.name).readBytes(), z.getInputStream(e).readBytes())
    }

    @Test fun `a recording is shared without a copy of it`() = runBlocking {
        val f = record(2.0)
        val inManifest = context.packageManager.resolveContentProvider(RecordingProvider.authority(context), 0)!!
        assertEquals(RecordingProvider::class.java.name, inManifest.name)
        assertEquals("only for whom the driver has chosen", false to true, inManifest.exported to inManifest.grantUriPermissions)
        val provider = Robolectric.buildContentProvider(RecordingProvider::class.java).create(RecordingProvider.authority(context)).get()
        assertNull(recordings.share("../trips"))
        assertNull(recordings.share("never"))
        free = 0
        val address = Uri.parse(recordings.share(f.name)!!)
        assertEquals("content://${context.packageName}.recordings/${f.name}.zip", address.toString())
        assertEquals("application/zip", provider.getType(address))
        val zip = RecordingProvider.ready.getValue(f.name)
        provider.query(address, null, null, null, null).use {
            assertTrue(it.moveToFirst())
            assertEquals("${f.name}.zip", it.getString(it.getColumnIndexOrThrow(OpenableColumns.DISPLAY_NAME)))
            assertEquals(zip.size, it.getLong(it.getColumnIndexOrThrow(OpenableColumns.SIZE)))
        }
        assertThrows(FileNotFoundException::class.java) { provider.openFile(address, "rw") }
        assertThrows(FileNotFoundException::class.java) { provider.openFile(Uri.parse("content://x/never.zip"), "r") }
        assertThrows(FileNotFoundException::class.java) { provider.openFile(Uri.parse("content://x/..%2Ftrips.zip"), "r") }

        // The desktop has no such system service: the way out is a pipe.
        val pipe = provider.openFile(address, "r")
        FakeDrive.until("everything is in the pipe, here a file") { pipe.statSize == zip.size }
        val piped = android.os.ParcelFileDescriptor.AutoCloseInputStream(pipe).use { it.readBytes() }
        check(File(context.cacheDir, "piped.zip").apply { writeBytes(piped) }, f)

        // As the system reads for the other app: pieces of any size from any place.
        val all = java.io.ByteArrayOutputStream().also(zip::writeTo).toByteArray()
        assertEquals(zip.size, all.size.toLong())
        check(File(context.cacheDir, "all.zip").apply { writeBytes(all) }, f)
        // Who reads from start to end needs no list.
        val names = ArrayList<String>()
        ZipInputStream(all.inputStream()).use { s -> while (true) { names += (s.nextEntry ?: break).name; s.readBytes() } }
        assertEquals(f.list()!!.size, names.size)
        val callback = ZipCallback(zip)
        assertEquals(zip.size, callback.onGetSize())
        val r = Random(1)
        repeat(500) {
            val at = r.nextInt(all.size + 10)
            val data = ByteArray(r.nextInt(1, 200_000))
            val n = callback.onRead(at.toLong(), data.size, data)
            assertEquals(minOf(data.size, maxOf(0, all.size - at)), n)
            assertArrayEquals(all.copyOfRange(minOf(at, all.size), minOf(at, all.size) + n), data.copyOf(n))
        }
        callback.onRelease()
        // After a restart of the app the address still works.
        RecordingProvider.ready.clear()
        provider.query(address, null, null, null, null).use { it.moveToFirst(); assertEquals(zip.size, it.getLong(1)) }
    }
}
