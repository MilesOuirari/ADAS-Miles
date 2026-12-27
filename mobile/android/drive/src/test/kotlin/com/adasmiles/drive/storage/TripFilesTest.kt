package com.adasmiles.drive.storage

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files

class TripFilesTest {
    private val root = Files.createTempDirectory("trips").toFile()
    private var free = 10_000_000_000L
    private val files = TripFiles(File(root, "trips"), "miles") { free }

    @Test fun `names are unique even if the clock was set back`() {
        val a = files.create(77).apply { writeText("a") }
        val b = files.create(77).apply { writeText("b") }
        assertEquals(listOf("77.miles", "77-1.miles"), listOf(a.name, b.name))
        assertEquals("b", files.find(b.name)!!.readText())
    }

    @Test fun `missing and empty files count as none`() {
        assertNull(files.find(null))
        assertNull(files.find("1.miles"))
        files.create(5).createNewFile()
        assertNull(files.find("5.miles"))
    }

    @Test fun `only files of the own folder can be reached`() {
        files.create(1).writeText("x")
        val other = File(root, "secret").apply { writeText("s") }
        assertNull(files.find("../secret"))
        files.delete("../secret")
        assertTrue(other.exists())
    }

    @Test fun `sweeping keeps what a trip still needs`() {
        for (i in 1L..3) files.create(i).writeText("x")
        files.sweep(listOf("2.miles"))
        assertEquals(listOf("2.miles"), files.folder.list()!!.toList())
        files.deleteAll()
        assertEquals(0, files.folder.list()!!.size)
    }

    @Test fun `room for recordings`() {
        assertTrue(files.roomToStart)
        free = 100_000_000
        assertFalse(files.roomToStart); assertTrue("a running one may go on", files.roomToGoOn)
        free = 50_000_000
        assertFalse(files.roomToGoOn)
    }
}
