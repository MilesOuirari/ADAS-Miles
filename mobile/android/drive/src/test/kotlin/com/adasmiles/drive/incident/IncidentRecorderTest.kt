package com.adasmiles.drive.incident

import android.media.MediaFormat
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.drive.camera.FrameCopy
import com.adasmiles.drive.camera.testFrame
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Shadows.shadowOf
import org.robolectric.shadows.ShadowLooper
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.file.Files
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.TimeUnit

@RunWith(AndroidJUnit4::class)
class IncidentRecorderTest {
    private val folder: File = Files.createTempDirectory("video").toFile()
    private val saved = CopyOnWriteArrayList<Pair<File, Double>>()

    private class FakeEncoder(val fails: Boolean = false, val writeFails: Boolean = false) : VideoEncoder {
        override val format = MediaFormat()
        var count = 0
        var closed = false
        var written: List<EncodedPicture> = emptyList()
        var rotation = -1
        override fun encode(picture: FrameCopy, out: (EncodedPicture) -> Unit) {
            if (fails) throw IllegalStateException("chip says no")
            out(EncodedPicture(picture.nanos / 1000, count++ % 10 == 0, ByteArray(10)))
        }
        override fun write(file: File, format: MediaFormat, rotation: Int, pictures: List<EncodedPicture>) {
            file.writeText("x")
            if (writeFails) throw IOException("disk full")
            written = pictures; this.rotation = rotation
        }
        override fun close() { closed = true }
    }

    private val encoders = mutableListOf<FakeEncoder>()
    private var make = { FakeEncoder() }
    private val recorder = IncidentRecorder({ File(folder, "${saved.size}-${System.nanoTime()}.mp4") }, { f, s -> saved += f to s }, { _, _ -> make().also { encoders += it } })
    private var time = 100.0

    /** Looper of the recorder's own thread; its clock only moves when told to. */
    private val loop by lazy { ShadowLooper.getAllLoopers().single { it.thread.name == "miles-video" && it !in others } }
    private val others = ShadowLooper.getAllLoopers().toSet()
    private val looper get() = shadowOf(loop)

    private fun film(seconds: Double, rotation: Int = 90) = repeat((seconds * 10).toInt()) {
        time += 0.1
        recorder.offer(testFrame(nanos = (time * 1e9).toLong(), rotation = rotation))
        looper.idleFor(100, TimeUnit.MILLISECONDS)
    }

    /** Every test leaves no recorder behind. */
    @After fun end() = recorder.close()

    @Test fun `half a minute before and a few seconds after are saved`() {
        recorder.open(); recorder.enabled = true
        film(60.0)
        recorder.save(); looper.idle()
        assertEquals("waits for the moments after", 0, saved.size)
        val pressed = time
        film(6.0)
        assertEquals(1, saved.size)
        val w = encoders.single().written
        assertTrue(w.first().key)
        assertEquals(pressed + 5, w.last().micros * 1e-6, 0.21)
        assertTrue("${saved[0].second}", saved[0].second in 29.5..32.0)
        assertEquals("upright in the player", 90, encoders.single().rotation)
    }

    @Test fun `off means nothing is kept, not even in memory`() {
        recorder.open()
        film(5.0)
        assertTrue(encoders.isEmpty())
        recorder.enabled = true
        film(5.0)
        recorder.enabled = false
        looper.idle()
        assertTrue(encoders.single().closed)
        recorder.save()
        looper.idleFor(10, TimeUnit.SECONDS)
        assertTrue(saved.isEmpty())
    }

    @Test fun `end of the drive does not lose a waiting incident`() {
        recorder.open(); recorder.enabled = true
        film(10.0)
        recorder.save(); looper.idle()
        val worker = loop.thread
        recorder.close()
        worker.join(20_000)
        assertFalse("the thread ends", worker.isAlive)
        assertEquals(1, saved.size)
        assertTrue(encoders.single().closed)
    }

    @Test fun `several triggers make one video`() {
        recorder.open(); recorder.enabled = true
        film(10.0)
        recorder.save(); recorder.save()
        film(3.0)
        recorder.save()
        film(10.0)
        assertEquals(1, saved.size)
    }

    @Test fun `a refusing video chip is asked only once`() {
        make = { FakeEncoder(fails = true) }
        recorder.open(); recorder.enabled = true
        film(3.0)
        assertEquals(1, encoders.size)
        recorder.save()
        film(6.0)
        assertTrue(saved.isEmpty())
    }

    @Test fun `a failed file is removed`() {
        make = { FakeEncoder(writeFails = true) }
        recorder.open(); recorder.enabled = true
        film(3.0)
        recorder.save()
        film(6.0)
        assertTrue(saved.isEmpty())
        assertEquals(0, folder.listFiles()!!.size)
    }

    @Test fun `a turned phone begins a new video`() {
        recorder.open(); recorder.enabled = true
        film(3.0)
        film(3.0, rotation = 0)
        assertEquals(2, encoders.size)
        assertTrue(encoders[0].closed)
        assertFalse(encoders[1].closed)
    }

    @Test fun `planes are copied between different layouts`() {
        val from = byteArrayOf(1, 9, 2, 9, 0, 3, 9, 4, 9, 0)          // step 2, line 5
        val out = ByteBuffer.allocate(8)
        ChipEncoder.copyPlane(from, 5, 2, 2, 2, out, 4, 1)
        assertArrayEquals(byteArrayOf(1, 2, 0, 0, 3, 4, 0, 0), out.array())
        val wide = ByteBuffer.allocate(8)
        ChipEncoder.copyPlane(byteArrayOf(1, 2, 3, 4), 2, 1, 2, 2, wide, 4, 2)
        assertArrayEquals(byteArrayOf(1, 0, 2, 0, 3, 0, 4, 0), wide.array())
        val same = ByteBuffer.allocate(6)
        ChipEncoder.copyPlane(byteArrayOf(1, 2, 9, 3, 4), 3, 1, 2, 2, same, 3, 1)
        assertArrayEquals(byteArrayOf(1, 2, 0, 3, 4, 0), same.array())
    }
}
