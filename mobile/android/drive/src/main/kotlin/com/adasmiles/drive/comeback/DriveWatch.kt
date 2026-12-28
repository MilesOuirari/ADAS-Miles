package com.adasmiles.drive.comeback

import android.app.Service
import android.content.Intent
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Messenger
import android.os.Process
import android.os.RemoteException
import android.os.SystemClock
import com.adasmiles.drive.Notifications

/**
 * Stands beside a drive in a small process of its own. If the process of the drive dies and is not back after some seconds,
 * the driver hears that the warnings are off and can go on with one tap: silence would look like "all clear".
 */
internal class DriveWatch : Service() {
    private val main = Handler(Looper.getMainLooper())
    private var over = false
    private var marked = true

    private val inbox = Messenger(Handler(Looper.getMainLooper()) { m ->
        when (m.what) {
            WATCH -> { marked = m.data.getBoolean(MARKED, true); m.data.getBinder(LIFE)?.let(::watch) }
            OVER -> over = true
        }
        true
    })

    override fun onBind(intent: Intent): IBinder = inbox.binder

    /** Also called when the other process has died; then there is still something to do. */
    override fun onUnbind(intent: Intent): Boolean {
        if (over) leave()
        return false
    }

    private fun watch(drive: IBinder) {
        life = drive
        over = false
        try { drive.linkToDeath({ died(drive) }, 0) } catch (_: RemoteException) { died(drive) }
    }

    private fun died(drive: IBinder) {
        val at = SystemClock.elapsedRealtime()
        // Not longer: soon after that Android stops processes that nobody needs.
        main.postDelayed({
            // It is back and watched again, by another object of this class in this process.
            if (life !== drive) return@postDelayed
            val left = DriveMark(this).left()
            val cutOff = if (left != null) left.lastMs <= at else !marked && !over
            if (cutOff) Notifications(this).showWarningsOff()
            leave()
        }, WAIT_MS)
    }

    private fun leave() = leaving(Process.myPid())

    companion object {
        const val WATCH = 1
        /** The drive has ended as it should. */
        const val OVER = 2
        const val LIFE = "life"
        /** False: the phone is full, so this drive has no [DriveMark]. Then only [OVER] tells a good end. */
        const val MARKED = "marked"
        const val WAIT_MS = 6_000L

        /** The process that is watched now. */
        internal var life: IBinder? = null

        /** Ends the process: it is of no use any more. Tests must stay alive. */
        internal var leaving: (Int) -> Unit = Process::killProcess
    }
}
