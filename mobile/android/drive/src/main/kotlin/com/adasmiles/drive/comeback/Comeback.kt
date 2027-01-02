package com.adasmiles.drive.comeback

import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.os.Binder
import android.os.Bundle
import android.os.IBinder
import android.os.Message
import android.os.Messenger
import android.os.RemoteException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch

/**
 * What a drive does so that the driver is not left alone if its process dies, for example because of a graphics driver.
 *
 * Android starts [com.adasmiles.drive.DriveService] again about a second later, and because the drive began on the screen
 * it may open camera and location again (Android 14, 15 and 16 keep this right for the service, not for the process).
 * After a second crash within two minutes, or where a maker has changed this, nothing starts: [DriveWatch] then tells the driver.
 */
internal class Comeback(private val context: Context, private val scope: CoroutineScope, private val mark: DriveMark = DriveMark(context)) {
    /** Dies with this process, and Android tells [DriveWatch] so. */
    private val life = Binder()
    private var watch: Messenger? = null
    @Volatile private var marked = false
    private var bound = false
    private var lastSign = 0L

    private val connection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName?, binder: IBinder?) {
            if (binder == null) return
            watch = Messenger(binder).also { tell(it, Message.obtain(null, DriveWatch.WATCH).apply { data = Bundle().apply {
                putBinder(DriveWatch.LIFE, life)
                putBoolean(DriveWatch.MARKED, marked)
            } }) }
        }
        override fun onServiceDisconnected(name: ComponentName?) { watch = null }
    }

    /** The process died a moment ago in the middle of a drive, and not again and again. */
    fun due(): Boolean = mark.left()?.let { mark.now() - it.lastMs < FRESH_MS && it.returns < MOST_RETURNS } == true

    /** A drive begins. If one was cut off before, this one is its continuation. */
    @Synchronized fun begin(again: Boolean) {
        marked = mark.begin(if (again) (mark.left()?.returns ?: 0) + 1 else 0)
        if (!bound) bound = context.bindService(Intent(context, DriveWatch::class.java), connection, Context.BIND_AUTO_CREATE)
    }

    /** Call it often; it writes every few seconds. */
    fun alive() {
        val now = mark.now()
        synchronized(this) { if (now - lastSign < SIGN_MS) return; lastSign = now }
        // The storage of a phone can be busy for a while, and warnings come from the thread that calls this.
        scope.launch(Dispatchers.IO) { mark.alive() }
    }

    @Synchronized fun end() {
        mark.end()
        watch?.let { tell(it, Message.obtain(null, DriveWatch.OVER)) }
        watch = null
        if (bound) context.unbindService(connection)
        bound = false
    }

    private fun tell(to: Messenger, what: Message) { try { to.send(what) } catch (_: RemoteException) { } }

    companion object {
        private const val SIGN_MS = 5_000L
        /** Later nobody knows whether this is still the same drive. */
        const val FRESH_MS = 3 * 60_000L
        private const val MOST_RETURNS = 3
    }
}
