package com.adasmiles.drive.chips

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.ChipTest
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.TestScope
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@OptIn(ExperimentalCoroutinesApi::class)
@RunWith(AndroidJUnit4::class)
class ChipLabTest {
    private class Bench : ChipBench {
        val untried = mutableSetOf("/m/users.tflite", "/m/scene.tflite")
        val log = mutableListOf<String>()
        /** Networks at which the other process dies, and how often. */
        val deaths = mutableMapOf<String, Int>()
        var hold: CompletableDeferred<Unit>? = null
        override fun networks() = listOf("/m/users.tflite", "/m/scene.tflite")
        override fun needsTrial(path: String) = path in untried
        override fun forget(path: String) { untried += path; log += "forget" }
        override suspend fun work(paths: List<String>, seconds: Float, all: Boolean, onDone: () -> Unit): Boolean {
            log += "process ${seconds.toInt()} s $all"
            for (p in paths) {
                hold?.await()
                val left = deaths[p] ?: 0
                if (left > 0) { deaths[p] = left - 1; log += "dies"; return false }
                log += p
                untried -= p
                onDone()
            }
            return true
        }
        override suspend fun together(paths: List<String>, seconds: Float): List<String> {
            log += "together"
            return if (log.count { it == "together" } == 1) emptyList() else listOf("fast")
        }
        val notes = mutableListOf<String>()
        override fun begin(paths: List<String>) { log += "begin" }
        override suspend fun askDrivers() { log += "drivers" }
        override fun note(network: String) { notes += network }
        override fun report(paths: List<String>, together: List<String>) = "report of ${paths.size} $together"
    }

    private val bench = Bench()
    private fun TestScope.lab() = ChipLab(bench, backgroundScope, StandardTestDispatcher(testScheduler)) { emptyList() }
    private fun test(body: suspend TestScope.() -> Unit) = runTest(testBody = body)

    @Test fun `chips are tried once, when the app is on the screen`() = test {
        val lab = lab()
        advanceTimeAndRun()
        assertEquals(emptyList<String>(), bench.log)
        lab.shown(true); advanceTimeAndRun()
        assertEquals(listOf("process 3 s false", "/m/users.tflite", "/m/scene.tflite"), bench.log)
        lab.shown(false); lab.shown(true); advanceTimeAndRun()
        assertEquals("nothing is left to try", 3, bench.log.size)
        assertEquals(ChipTest.None, lab.test.value)
    }

    @Test fun `a driver that breaks does not stop the others`() = test {
        bench.deaths["/m/users.tflite"] = 2
        lab().shown(true); advanceTimeAndRun()
        assertEquals(listOf("dies", "dies", "/m/users.tflite", "/m/scene.tflite"), bench.log.filter { "process" !in it })
    }

    @Test fun `it gives up at last`() = test {
        bench.deaths["/m/users.tflite"] = 1000
        lab().shown(true); advanceTimeAndRun()
        assertEquals(18, bench.log.count { it == "dies" })
    }

    @Test fun `a drive comes first`() = test {
        val lab = lab()
        bench.hold = CompletableDeferred()
        lab.shown(true); advanceTimeAndRun()
        lab.driving(true)
        bench.hold!!.complete(Unit); advanceTimeAndRun()
        assertEquals("ended in the middle", listOf("process 3 s false"), bench.log)
        lab.measure(); advanceTimeAndRun()
        assertEquals("not during a drive", ChipTest.None, lab.test.value)
        lab.driving(false); advanceTimeAndRun()
        assertTrue("goes on afterwards", bench.untried.isEmpty())
    }

    @Test fun `measuring starts from nothing and ends with a report`() = test {
        val lab = lab()
        bench.untried.clear()
        bench.hold = CompletableDeferred()
        bench.deaths["/m/scene.tflite"] = 1
        lab.shown(true); lab.measure(); lab.measure(); advanceTimeAndRun()
        assertEquals(ChipTest.Running(0f, "users"), lab.test.value)
        bench.hold!!.complete(Unit); advanceTimeAndRun()
        assertEquals(
            listOf("begin", "forget", "forget", "drivers", "process 20 s true", "/m/users.tflite", "dies", "process 20 s true", "/m/scene.tflite", "together", "together"),
            bench.log,
        )
        assertEquals("the log and the warmth after every network and every death", listOf("users", "scene", "scene", ChipLab.TOGETHER), bench.notes)
        assertEquals(ChipTest.Done("report of 2 [fast]"), lab.test.value)
    }

    @Test fun `a stopped measurement leaves no chip untried`() = test {
        val lab = lab()
        bench.untried.clear()
        lab.shown(true)
        bench.hold = CompletableDeferred()
        lab.measure(); advanceTimeAndRun()
        lab.stop()
        assertEquals(ChipTest.None, lab.test.value)
        bench.hold!!.complete(Unit); advanceTimeAndRun()
        assertTrue(bench.untried.isEmpty())
        assertEquals("process 3 s false", bench.log.last { "process" in it })
    }

    /** Work in the background scope is not waited for by advanceUntilIdle alone. */
    private fun TestScope.advanceTimeAndRun() { testScheduler.advanceTimeBy(60_000); testScheduler.runCurrent(); advanceUntilIdle() }
}
