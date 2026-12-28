package com.adasmiles.drive.chips

import android.app.Service
import android.content.Intent
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.Process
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
        if (m.what == START && worker == null && !ending) {
            val order = m.data
            val answers = m.replyTo
            worker = thread(name = "chips", priority = Thread.NORM_PRIORITY) { work(order, answers) }
        }
        true
    })

    override fun onBind(intent: Intent): IBinder = inbox.binder

    override fun onUnbind(intent: Intent): Boolean {
        ending = true
        Networks.stopTrial(true)
        val w = worker
        // Nothing of the drivers stays in memory. No trial is running any more, so nothing looks like a crash.
        thread { w?.join(); Process.killProcess(Process.myPid()) }
        return false
    }

    private fun work(order: Bundle, answers: Messenger) {
        ChipHost.set(this)
        val paths = order.getStringArrayList(PATHS).orEmpty()
        try {
            if (order.getBoolean(TOGETHER)) {
                val result = Networks.together(DriveLoad.of(ModelPaths(emptyList(), "", paths)), ChipHost.threads, order.getFloat(SECONDS))
                answers.send(Message.obtain(null, DONE).apply { data = Bundle().apply { putStringArrayList(LINES, ArrayList(result.map(DriveLoad::line))) } })
            } else paths.forEachIndexed { i, path ->
                Networks.trial(path, ChipHost.threads, order.getFloat(SECONDS), order.getBoolean(ALL))
                answers.send(Message.obtain(null, DONE, i, 0))
            }
        } catch (e: RemoteException) { Log.i("miles", "nobody waits for the chips any more", e) }
    }

    companion object {
        const val START = 1
        /** arg1 = position of the network that is finished. */
        const val DONE = 2
        const val PATHS = "paths"
        const val SECONDS = "seconds"
        const val ALL = "all"
        /** All networks at the same time instead of one after the other; [LINES] of the only answer tell how it went. */
        const val TOGETHER = "together"
        const val LINES = "lines"

        /** This process is about to go. Who asks now sees it die and asks the next one. */
        @Volatile private var ending = false
    }
}
