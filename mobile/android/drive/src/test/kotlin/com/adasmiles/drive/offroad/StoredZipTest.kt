package com.adasmiles.drive.offroad

import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test
import java.io.File
import java.io.IOException
import java.io.OutputStream
import java.io.RandomAccessFile
import java.nio.file.Files
import java.util.zip.ZipFile

class StoredZipTest {
    private val folder: File = Files.createTempDirectory("zip").toFile()
    @After fun tidy() { folder.deleteRecursively() }

    /** Files with holes: they count as 4.3 GB and take no room. So does the copy, because zeros are left out when it is written. */
    @Test fun `more than 4 GB can be opened by others`() {
        val recording = File(folder, "r").apply { mkdirs() }
        val large = 1_080_000_000L
        for (i in 0..3) RandomAccessFile(File(recording, "video_00$i.mp4"), "rw").use { it.setLength(large); it.seek(large - 4); it.writeInt(i + 1) }
        File(recording, "zzz.csv").writeText("t,x\n")
        val zip = StoredZip.of(recording)
        val out = File(folder, "all.zip")
        RandomAccessFile(out, "rw").use { o ->
            zip.writeTo(object : OutputStream() {
                private val nothing = ByteArray(256 * 1024)
                override fun write(b: Int) = o.write(b)
                override fun write(b: ByteArray, off: Int, len: Int) {
                    if (b.contentEquals(nothing)) o.seek(o.filePointer + len) else o.write(b, off, len)
                }
            })
        }
        assertEquals(zip.size, out.length())
        ZipFile(out).use { z ->
            assertEquals(5, z.size())
            assertEquals("t,x\n", z.getInputStream(z.getEntry("r/zzz.csv")).reader().readText())
            val last = z.getEntry("r/video_003.mp4")
            assertEquals(large, last.size)
            z.getInputStream(last).use { s ->
                var left = large - 1
                while (left > 0) left -= s.skip(left)
                assertEquals(4, s.read())
            }
        }
    }

    @Test fun `a file that is too large for the form is refused`() {
        assertThrows(IOException::class.java) { StoredZip.plan(listOf(StoredZip.Entry("a", File("a"), 0xFFFFFFFFL, 0, 0))) }
        assertEquals("only the end of an empty zip file", 22L, StoredZip.plan(emptyList()).size)
    }
}
