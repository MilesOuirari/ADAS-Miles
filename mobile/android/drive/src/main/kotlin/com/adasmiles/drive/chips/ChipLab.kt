package com.adasmiles.drive.chips

import android.util.Log
import com.adasmiles.contracts.ChipTest
import com.adasmiles.contracts.NetworkAtWork
import com.adasmiles.contracts.PhoneChips
import com.adasmiles.engine.Networks
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.launch
import java.io.File

/** What the lab needs from the phone. Tests replace it. */
internal interface ChipBench {
    /** Networks of the app, float files. */
    fun networks(): List<String>
    fun needsTrial(path: String): Boolean
    fun forget(path: String)
    /**
     * Tries networks in another process and names each one that is finished. False if that process died.
     * When it is cancelled the other process ends at once, whatever a driver is doing there.
     */
    suspend fun work(paths: List<String>, seconds: Float, all: Boolean, onDone: () -> Unit): Boolean
    /** All of them at the same time, in another process: a line about each. Empty if that process died. */
    suspend fun together(paths: List<String>, seconds: Float): List<String>

    /** A measurement begins, and [forget] follows: keeps for the report what was known about the chips. */
    fun begin(paths: List<String>)
    /** For the report: what the drivers say about themselves. */
    suspend fun askDrivers()
    /** For the report, whenever a network is finished or its process died: how warm it is and what the log says. */
    fun note(network: String)
    fun report(paths: List<String>, together: List<String>): String
}

/**
 * Finds the best chip for every network: in the background after the installation, an update or a new Android, and
 * on request with more patience. Never while driving: a drive that begins has the phone for itself at once, and what
 * is missing then follows afterwards.
 */
internal class ChipLab(
    private val bench: ChipBench, private val scope: CoroutineScope, private val io: CoroutineDispatcher = Dispatchers.IO,
    private val open: () -> List<NetworkAtWork> = { Networks.atWork().map { NetworkAtWork(it.net.removeSuffix(".tflite"), it.way, it.ms, it.perSecond) } },
) : PhoneChips {
    private val testFlow = MutableStateFlow<ChipTest>(ChipTest.None)
    override val test: StateFlow<ChipTest> get() = testFlow
    private var job: Job? = null
    private var onScreen = false
    private var driving = false

    override fun atWork() = open()

    /** Trials need the app on the screen: Android stops everything else in the middle of a measurement. */
    @Synchronized fun shown(visible: Boolean) { onScreen = visible; decide() }

    @Synchronized fun driving(yes: Boolean) { driving = yes; decide() }

    private fun decide() {
        if (!onScreen || driving) { cancel(); return }
        if (job?.isActive == true) return
        job = scope.launch(io) {
            delay(AFTER_START_MS)
            val open = bench.networks().filter(bench::needsTrial)
            if (open.isNotEmpty() && !tryAll(open, SHORT_S, false) {}) Log.w("miles", "chips: some networks stay on the CPU")
        }
    }

    @Synchronized override fun measure() {
        if (driving || testFlow.value is ChipTest.Running) return
        val before = job
        before?.cancel()
        testFlow.value = ChipTest.Running(0f, "")
        job = scope.launch(io) {
            before?.join()
            val all = bench.networks()
            fun name(i: Int) = all.getOrNull(i)?.let { File(it).name.removeSuffix(".tflite") }.orEmpty()
            testFlow.value = ChipTest.Running(0f, name(0))
            bench.begin(all)
            all.forEach(bench::forget)
            bench.askDrivers()
            tryAll(all, LONG_S, true, died = { bench.note(name(it)) }) { done ->
                bench.note(name(done - 1))
                testFlow.value = ChipTest.Running(done / (all.size + 1f), name(done))
            }
            val together = together(all)
            bench.note(TOGETHER)
            testFlow.value = ChipTest.Done(bench.report(all, together))
        }
    }

    @Synchronized override fun stop() {
        cancel()
        decide()
    }

    private fun cancel() {
        job?.cancel()
        job = null
        if (testFlow.value is ChipTest.Running) testFlow.value = ChipTest.None
    }

    /** False if the process died so often that it makes no sense to go on. */
    private suspend fun tryAll(paths: List<String>, seconds: Float, all: Boolean, died: (Int) -> Unit = {}, onDone: (Int) -> Unit): Boolean {
        var done = 0
        repeat(MOST_DEATHS * paths.size) {
            if (bench.work(paths.drop(done), seconds, all) { onDone(++done) }) return true
            died(done)
            // Every death is remembered with the way that caused it, so the next process goes on behind it.
            delay(AFTER_DEATH_MS)
        }
        return false
    }

    /** The process of the trials before may be just ending, so one that dies is not the last word. */
    private suspend fun together(paths: List<String>): List<String> {
        repeat(MOST_DEATHS) {
            delay(AFTER_DEATH_MS)
            bench.together(paths, LONG_S).let { if (it.isNotEmpty()) return it }
        }
        return emptyList()
    }

    internal companion object {
        /** In place of the name of a network. */
        const val TOGETHER = "*"
        private const val AFTER_START_MS = 2000L
        private const val AFTER_DEATH_MS = 500L
        private const val SHORT_S = 3f
        private const val LONG_S = 20f
        /** Per network: three ways on GPU and NPU, each may be closed from outside twice before it counts. */
        private const val MOST_DEATHS = 9
    }
}
