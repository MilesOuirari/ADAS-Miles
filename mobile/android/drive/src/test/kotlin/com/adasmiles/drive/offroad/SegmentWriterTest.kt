package com.adasmiles.drive.offroad

import com.adasmiles.drive.incident.EncodedPicture
import com.adasmiles.drive.camera.FrameCopy
import com.adasmiles.drive.camera.testFrame
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files

class SegmentWriterTest {
    private val folder: File = Files.createTempDirectory("segment").toFile()
    private val file = File(folder, "video.mp4")
    @After fun tidy() { folder.deleteRecursively() }

    private fun pictures(count: Int): Pair<H264.Sets, List<EncodedPicture>> {
        val e = PcmEncoder(64, 48)
        val out = ArrayList<EncodedPicture>()
        repeat(count) { i -> e.encode(FrameCopy().apply { take(testFrame(nanos = 7_000_000_000 + i * 50_000_000L + (i % 3) * 1_000_000, y = 28 + i, corner = 28)) }, false) { out += it } }
        e.finish { out += it }
        return H264.sets(e.sets!!)!! to out
    }

    private fun write(pictures: Int, close: Boolean, rotation: Int = 0): SegmentWriter {
        val (sets, list) = pictures(pictures)
        file.delete()
        return SegmentWriter(file, Mp4Head(64, 48, rotation, sets)).also { w -> list.forEach(w::add); if (close) w.close() }
    }

    @Test fun `a piece of the stream gets its length, repeated descriptions are left out`() {
        val stream = byteArrayOf(0, 0, 0, 1, 0x67, 1, 2, 3, 0, 0, 0, 1, 0x68, 4, 0, 0, 1, 9, 0x10, 0, 0, 1, 0x65, 0, 0, 3, 1, 7, 0, 0, 1, 0x65, 8, 0)
        assertArrayEquals(byteArrayOf(0, 0, 0, 6, 0x65, 0, 0, 3, 1, 7, 0, 0, 0, 2, 0x65, 8), H264.forFile(stream))
        val sets = H264.sets(stream)!!
        assertArrayEquals(byteArrayOf(0x67, 1, 2, 3), sets.sps)
        assertArrayEquals(byteArrayOf(0x68, 4), sets.pps)
        assertNull(H264.sets(byteArrayOf(0, 0, 1, 0x67, 1, 2, 3)))
        assertEquals(0, H264.forFile(ByteArray(0)).size)
        assertEquals(0, H264.forFile(byteArrayOf(0, 0, 1)).size)
    }

    @Test fun `an open file holds all but the last second`() {
        Video.needed()
        val w = write(150, close = false)
        assertEquals(file.length(), w.bytes)
        assertTrue("${w.written}", w.written in 130..149)
        assertEquals(List(w.written) { 0 to it }, Video.pictures(file).map { FakeDrive.number(it.first, it.second) })
        w.close()
        assertEquals(150, w.written)
        assertEquals(150, Video.pictures(file).size)
        assertEquals("150", Video.entry(file, "stream=nb_frames"))
    }

    @Test fun `every way of being turned`() {
        Video.needed()
        for ((rotation, told) in mapOf(0 to "", 90 to "-90", 180 to "-180", 270 to "90")) {
            write(25, close = true, rotation)
            assertEquals(told, Video.entry(file, "stream_side_data=rotation"))
        }
    }

    @Test fun `cut anywhere, a file gives back its whole seconds`() {
        Video.needed()
        write(90, close = false)
        val open = file.readBytes()
        val whole = SegmentRepair.repair(file)
        assertTrue("$whole", whole in 60..89)
        assertEquals("$whole", Video.entry(file, "stream=nb_frames"))
        write(90, close = true)
        val closed = file.readBytes()
        assertEquals("a finished file stays as it is", 90, SegmentRepair.repair(file))
        assertArrayEquals(closed, file.readBytes())

        // The writing of the end was interrupted: the list stands there, whole or in part, but the head does not say so yet.
        val covered = closed.copyOf().also { b -> open.copyInto(b, 0, 0, 64) }
        val cuts = listOf(0, 7, 40, 60, 500, 700, 800, 950, open.size / 3, open.size / 2, open.size - 1, open.size, open.size + 1, covered.size - 5, covered.size)
        for (cut in cuts) {
            file.writeBytes(covered.copyOf(cut))
            val count = SegmentRepair.repair(file)
            if (cut < 1000) { assertEquals("cut at $cut", 0, count); continue }
            assertTrue("cut at $cut: $count", if (cut > open.size) count == 90 || count == whole else count <= whole)
            val seen = Video.pictures(file)
            assertEquals("cut at $cut", List(count) { 0 to it }, seen.map { FakeDrive.number(it.first, it.second) })
            assertEquals("", Video.complaints(file))
            assertEquals("a second time", count, SegmentRepair.repair(file))
        }
    }

    @Test fun `a file of something else is not touched`() {
        file.writeText("no video at all, but long enough to look at")
        assertEquals(0, SegmentRepair.repair(file))
        assertEquals("no video at all, but long enough to look at", file.readText())
    }

    @Test fun `times must go forward`() {
        val (sets, list) = pictures(3)
        SegmentWriter(file, Mp4Head(64, 48, 0, sets)).use { w ->
            w.add(list[1])
            assertThrows(IllegalStateException::class.java) { w.add(list[0]) }
        }
    }

    /** With a stream like that of a video chip: pictures that need the ones before them, and the high profile. */
    @Test fun `a compressed stream comes out as it went in`() {
        Video.needed()
        val raw = File(folder, "chip.h264")
        Video.make("-f", "lavfi", "-i", "testsrc2=size=640x480:rate=20:duration=5", "-c:v", "libx264", "-profile:v", "high", "-bf", "0", "-g", "40", "-pix_fmt", "yuv420p", "-x264-params", "aud=1:slices=1", raw.path)
        val stream = raw.readBytes()
        val starts = (0..stream.size - 5).filter { stream[it].toInt() == 0 && stream[it + 1].toInt() == 0 && stream[it + 2].toInt() == 1 && stream[it + 3].toInt() and 31 == 9 }
        assertEquals(100, starts.size)
        val sets = H264.sets(stream)!!
        SegmentWriter(file, Mp4Head(640, 480, 90, sets)).use { w ->
            starts.forEachIndexed { i, s ->
                val one = stream.copyOfRange(s, starts.getOrElse(i + 1) { stream.size })
                w.add(EncodedPicture(i * 50_000L, i % 40 == 0, one))
            }
        }
        assertEquals("", Video.complaints(file))
        assertEquals("h264,High,640,480,100", Video.entry(file, "stream=codec_name,profile,width,height,nb_frames"))
        assertEquals(List(100) { it * 50_000L }, Video.times(file).map { Math.round(it * 1e6) })
        fun sums(f: File) = File(folder, "sums").let { out ->
            Video.make("-noautorotate", "-i", f.path, "-fps_mode", "passthrough", "-f", "framehash", "-hash", "md5", out.path)
            out.readLines().filter { !it.startsWith("#") }.map { it.substringAfterLast(',').trim() }
        }
        assertEquals(sums(raw), sums(file))
        assertEquals(100, sums(file).size)
    }
}
