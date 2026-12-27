package com.adasmiles.drive.link

import kotlinx.coroutines.flow.StateFlow
import java.io.Closeable
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.util.concurrent.locks.LockSupport

/** The only part that needs Bluetooth. Everything that blocks ends with an IOException when it is closed. */
internal interface Radio {
    /** Switched on and allowed. */
    val ready: StateFlow<Boolean>
    /** Lets a paired phone in. */
    fun door(): Door
    /** A connection to the paired phone with this address, not yet opened. */
    fun line(address: String): Line
}

internal interface Door : Closeable {
    /** Waits until somebody connects. */
    fun accept(): Line
}

internal interface Line : Closeable {
    val input: InputStream
    val output: OutputStream
    /** Name of the other phone; empty if it has none. */
    val name: String
    /** Connects, which can take many seconds. Not needed for a line that came through a [Door]. */
    fun open()
}

/** A thread that waits for the other phone most of the time and still ends at once. */
internal abstract class LinkThread(name: String) : Closeable {
    @Volatile protected var running = true
        private set
    private var held: Closeable? = null
    protected val thread = Thread(::run, name).apply { isDaemon = true }

    protected abstract fun run()

    /** Closes [what] together with this thread, also if that has happened just now. */
    protected fun <T : Closeable> hold(what: T): T {
        synchronized(this) {
            held = what
            if (running) return what
        }
        what.close()
        throw IOException("closed")
    }

    /** Ends whatever the thread is waiting for. */
    protected fun letGo() { synchronized(this) { held }?.close() }

    protected fun rest(seconds: Double) {
        val end = System.nanoTime() + (seconds * 1e9).toLong()
        while (running) {
            val left = end - System.nanoTime()
            if (left <= 0) return
            LockSupport.parkNanos(this, left)
        }
    }

    override fun close() {
        synchronized(this) { running = false }
        LockSupport.unpark(thread)
        letGo()
    }
}
