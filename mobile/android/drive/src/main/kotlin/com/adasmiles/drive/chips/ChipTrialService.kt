package com.adasmiles.drive.chips

import android.app.Service
import android.content.Intent
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.RemoteException
import android.util.Log
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.engine.Networks
import kotlin.concurrent.thread

/**
 * Tries the chips in a process of its own: if a driver breaks, only this process ends, and the next one goes on
 * behind the chip that failed. Works while somebody is bound.
 */
internal class ChipTrialService : Service() {
    private var worker: Thread? = null

    private val inbox = Messenger(Handler(Looper.getMainLooper()) { m ->
        if (m.what == END) Networks.endTrial()
        else if (m.what == START && worker == null) {
            val order = m.data
            val answers = m.replyTo
            worker = thread(name = "chips", priority = Thread.NORM_PRIORITY) { work(order, answers) }
        }
        true
    })

    override fun onBind(intent: Intent): IBinder = inbox.binder

    /**
     * Nothing of the drivers stays in memory, and a drive never waits for one of them: preparing a network can take
     * minutes. All that is worth keeping is already in a file.
     */
    override fun onUnbind(intent: Intent): Boolean { Networks.endTrial(); return false }

    private fun work(order: Bundle, answers: Messenger) {
        ChipHost.set(this)
        val paths = order.getStringArrayList(PATHS).orEmpty()
        try {
            if (order.getBoolean(DRIVERS)) answer(answers, Networks.drivers())
            else if (order.getBoolean(TOGETHER)) {
                val result = Networks.together(DriveLoad.of(ModelPaths(emptyList(), "", paths)), ChipHost.threads, order.getFloat(SECONDS))
                answer(answers, result.map(DriveLoad::line))
            } else paths.forEachIndexed { i, path ->
                val tried = Networks.trial(path, ChipHost.threads, order.getFloat(SECONDS), order.getBoolean(ALL))
                // A driver that hangs blocks its chip for the rest of this process. The next process goes on.
                if (Networks.needsTrial(path) && Networks.results(path).size == tried.size) Networks.endTrial()
                answers.send(Message.obtain(null, DONE, i, 0))
            }
        } catch (e: RemoteException) { Log.i("miles", "nobody waits for the chips any more", e) }
    }

    private fun answer(to: Messenger, lines: List<String>) =
        to.send(Message.obtain(null, DONE).apply { data = Bundle().apply { putStringArrayList(LINES, ArrayList(lines)) } })

    companion object {
        const val START = 1
        /** arg1 = position of the network that is finished. */
        const val DONE = 2
        /** The process ends at once. */
        const val END = 3
        const val PATHS = "paths"
        const val SECONDS = "seconds"
        const val ALL = "all"
        /** All networks at the same time instead of one after the other; [LINES] of the only answer tell how it went. */
        const val TOGETHER = "together"
        /** Only what the drivers say about themselves, also in [LINES]. */
        const val DRIVERS = "drivers"
        const val LINES = "lines"
    }
}
