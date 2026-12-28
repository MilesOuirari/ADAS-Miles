package com.adasmiles.drive.chips

import android.app.Application
import android.content.ComponentName
import android.os.Handler
import android.os.Looper
import android.os.Message
import android.os.Messenger
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.async
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Shadows.shadowOf

/** The way to the process that tries the chips. */
@RunWith(AndroidJUnit4::class)
class PhoneBenchTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val orders = mutableListOf<Message>()
    private val scope = CoroutineScope(Dispatchers.Unconfined + Job())

    init {
        val other = Messenger(Handler(Looper.getMainLooper()) { orders += Message.obtain(it); true })
        shadowOf(app).setComponentNameAndServiceForBindService(ComponentName(app, ChipTrialService::class.java), other.binder)
    }

    private val bench = PhoneBench(app) { emptyList() }
    private fun idle() = shadowOf(Looper.getMainLooper()).idle()
    private fun what() = orders.map { it.what }

    @Test fun `a drive that begins ends the other process at once`() {
        val work = scope.async { bench.work(listOf("/m/a.tflite", "/m/b.tflite"), 3f, false) {} }
        idle()
        assertEquals(listOf(ChipTrialService.START), what())
        work.cancel()
        assertEquals("nothing to wait for", 1, shadowOf(app).unboundServiceConnections.size)
        idle()
        assertEquals(listOf(ChipTrialService.START, ChipTrialService.END), what())
    }

    @Test fun `every finished network is told, and then the other process may go`() {
        var done = 0
        val work = scope.async { bench.work(listOf("/m/a.tflite", "/m/b.tflite"), 3f, true) { done++ } }
        idle()
        assertEquals(listOf("/m/a.tflite", "/m/b.tflite"), orders.single().data.getStringArrayList(ChipTrialService.PATHS))
        repeat(2) { orders[0].replyTo.send(Message.obtain(null, ChipTrialService.DONE)); idle(); assertEquals(it + 1, done) }
        assertTrue(work.isCompleted && runBlocking { work.await() })
        assertEquals(1, shadowOf(app).unboundServiceConnections.size)
        assertEquals("it ends by itself", 1, orders.size)
    }

    @Test fun `a process that dies is an answer too`() {
        val work = scope.async { bench.work(listOf("/m/a.tflite"), 3f, true) {} }
        idle()
        shadowOf(app).boundServiceConnections.single().onServiceDisconnected(null)
        assertTrue(work.isCompleted)
        assertFalse(runBlocking { work.await() })
    }
}
