package com.adasmiles.drive.incident

import android.content.Context
import android.net.Uri
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.drive.storage.MilesDatabase
import com.adasmiles.drive.storage.TripFiles
import com.adasmiles.drive.storage.forgetSharedFolders
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File

@RunWith(AndroidJUnit4::class)
class IncidentsTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val db = MilesDatabase.open(context, null)
    private val folder = File(context.noBackupFilesDir, "incidents")
    private val day = 24 * 3600_000L
    private var now = 1_780_000_000_000L
    private val incidents = Incidents(context, db.incidents(), TripFiles(folder, "mp4")) { now }

    @Before fun freshProvider() = forgetSharedFolders()
    @After fun close() = db.close()

    private suspend fun film(): Incident {
        val file = incidents.newFile().apply { writeText("video") }
        incidents.add(file, 34.5)
        return incidents.all.first().first()
    }

    @Test fun `videos are deleted after 14 days unless kept`() = runBlocking {
        val old = film()
        val kept = film()
        incidents.keep(kept.id, true)
        now += 13 * day
        val young = film()
        incidents.tidy()
        assertEquals("two weeks are not over", 3, incidents.all.first().size)
        now += 2 * day
        incidents.tidy()
        assertEquals(setOf(kept.id, young.id), incidents.all.first().map { it.id }.toSet())
        assertFalse(File(old.path).exists())
        assertTrue(File(kept.path).exists() && File(young.path).exists())
        incidents.keep(kept.id, false)
        incidents.tidy()
        assertEquals("no longer kept", listOf(young.id), incidents.all.first().map { it.id })
    }

    @Test fun `deleting leaves no file, and files without entry are removed`() = runBlocking {
        val a = film()
        film()
        incidents.delete(a.id)
        incidents.delete(a.id)
        assertEquals(1, folder.list()!!.size)
        File(folder, "cut off by a crash.mp4").writeText("x")
        incidents.tidy()
        assertEquals(1, folder.list()!!.size)
        incidents.deleteAll()
        assertEquals(0, folder.list()!!.size + incidents.all.first().size)
    }

    @Test fun `a video can be shared as a copy`() = runBlocking {
        val a = film()
        val address = Uri.parse(incidents.share(a.id)!!)
        assertArrayEquals("video".toByteArray(), context.contentResolver.openInputStream(address)!!.use { it.readBytes() })
        File(a.path).delete()
        assertNull("the file is gone", incidents.share(a.id))
        assertNull("never existed", incidents.share(99))
    }
}
