package com.adasmiles.drive.link

import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.util.ArrayDeque
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.SynchronousQueue
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.MutableStateFlow

/** Two phones in memory instead of Bluetooth, as slow and unreliable as a test wants. */
internal class Air {
    val holder = Phone("Holder")
    val dashboard = Phone("Dashboard")
    val cables = CopyOnWriteArrayList<Cable>()
    val cable get() = cables.last()
    @Volatile var calls = 0
    @Volatile var doors = 0
    @Volatile private var open: OpenDoor? = null
    /** How new cables are. */
    @Volatile var way = 0L
    @Volatile var room = 4096
    /** The phones are close enough. */
    @Volatile var near = true

    fun listening() = open != null

    inner class Phone(val name: String) : Radio {
        override val ready = MutableStateFlow(true)

        override fun door(): Door {
            if (!ready.value) throw IOException("Bluetooth is off")
            check(open == null) { "two doors at once" }
            return OpenDoor().also { open = it; doors++ }
        }

        override fun line(address: String): Line = object : Line {
            private var end: Line? = null
            private var closed = false
            override val input get() = end!!.input
            override val output get() = end!!.output
            override val name get() = address
            override fun open() {
                calls++
                val there = open?.takeIf { near } ?: throw IOException("refused")
                val c = Cable(this@Phone.name, address, way, room)
                synchronized(this) { if (closed) throw IOException("closed"); end = c.caller }
                if (!there.guests.offer(c.called, 1, TimeUnit.SECONDS)) throw IOException("no answer")
                cables += c
            }
            override fun close() { synchronized(this) { closed = true; end }?.close() }
        }
    }

    private inner class OpenDoor : Door {
        val guests = SynchronousQueue<Line>()
        @Volatile private var closed = false
        override fun accept(): Line {
            while (!closed) guests.poll(5, TimeUnit.MILLISECONDS)?.let { return it }
            throw IOException("closed")
        }
        override fun close() { closed = true; if (open === this) open = null }
    }
}

/** A connection. [way]: milliseconds until something arrives. [room]: bytes that can be on the way before writing has to wait. */
internal class Cable(callerName: String, calledName: String, @Volatile var way: Long, private val room: Int) {
    private val there = Pipe()
    private val back = Pipe()
    val caller: Line = End(calledName, back, there)
    val called: Line = End(callerName, there, back)
    /** A radio shadow: nothing arrives. When it ends, everything arrives at once. */
    @Volatile var stuck = false
    /** Reading fails in a way it should not, as on some phones. */
    @Volatile var faulty = false
    /** Bytes the caller has not read yet. */
    val waiting get() = back.size

    fun cut() { there.close(); back.close() }
    /** Something else than our messages, on its way to the caller. */
    fun disturb(noise: ByteArray) = back.output.write(noise)
    /** Only the first [bytes] of what is sent to the caller next arrive; then the connection is gone. */
    fun cutAfter(bytes: Int) { back.left = bytes }

    private inner class End(override val name: String, override val input: InputStream, private val to: Pipe) : Line {
        override val output get() = to.output
        override fun open() = Unit
        override fun close() = cut()
    }

    private inner class Pipe : InputStream() {
        private inner class Chunk(val bytes: ByteArray, val due: Long) { var used = 0 }
        @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN") private val lock = Object()
        private val chunks = ArrayDeque<Chunk>()
        private var closed = false
        var left = Int.MAX_VALUE
        val size get() = synchronized(lock) { chunks.sumOf { it.bytes.size - it.used } }

        override fun read(): Int = ByteArray(1).let { if (read(it, 0, 1) < 0) -1 else it[0].toInt() and 255 }

        override fun read(b: ByteArray, off: Int, len: Int): Int {
            while (true) synchronized(lock) {
                check(!faulty) { "socket" }
                val c = chunks.peek()
                if (c != null && !stuck && System.nanoTime() >= c.due) {
                    val n = minOf(len, c.bytes.size - c.used)
                    c.bytes.copyInto(b, off, c.used, c.used + n)
                    c.used += n
                    if (c.used == c.bytes.size) chunks.remove()
                    lock.notifyAll()
                    return n
                }
                if (closed && c == null) return -1
                lock.wait(1)
            }
        }

        val output = object : OutputStream() {
            override fun write(b: Int) = write(byteArrayOf(b.toByte()))
            override fun write(b: ByteArray, off: Int, len: Int) {
                synchronized(lock) {
                    while (!closed && chunks.sumOf { it.bytes.size - it.used } + len > room) lock.wait(1)
                    if (closed) throw IOException("closed")
                    val n = minOf(len, left)
                    left -= if (left == Int.MAX_VALUE) 0 else n
                    if (n > 0) chunks += Chunk(b.copyOfRange(off, off + n), System.nanoTime() + way * 1_000_000)
                    if (n < len) closed = true
                    lock.notifyAll()
                }
            }
        }

        /** Like Bluetooth: what is still on its way is lost. */
        override fun close() = synchronized(lock) { closed = true; chunks.clear(); lock.notifyAll() }
    }
}
