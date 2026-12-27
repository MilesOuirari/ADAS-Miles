package com.adasmiles.drive.link

import android.util.Log
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.SharedMoment
import java.io.IOException
import java.util.concurrent.atomic.AtomicReference
import java.util.concurrent.locks.LockSupport
import kotlin.concurrent.thread
import kotlinx.coroutines.delay

/**
 * In the phone that watches the road, for the length of one drive: lets one receiver in at a time and tells it the
 * newest state ten times per second. The drive only ever leaves a state here ([offer]) and goes on; there is no queue,
 * so a slow receiver misses states instead of getting them late.
 */
internal class LinkSender(
    private val radio: Radio, private val hello: Message.Hello, private val seconds: () -> Double,
    /** Name of the connected receiver, null = nobody is there. */
    private val onReceiver: (String?) -> Unit,
) : LinkThread("miles-link-send") {
    private class Newest(val moment: SharedMoment, val time: Double, val since: Double)

    private val newest = AtomicReference<Newest?>()
    @Volatile private var over = false
    @Volatile private var serving = false

    init { thread.start() }

    /**
     * From any thread, never waits. [time] is the time of the reading, null before the first one. The drive offers from
     * two threads: an older reading does not replace a newer one with a warning in it.
     */
    fun offer(moment: SharedMoment, time: Double?) {
        val new = Newest(moment, time ?: NOTHING_YET, seconds())
        newest.updateAndGet { if (it != null && it.time > new.time) it else new }
        if (moment.alert.level == AlertLevel.CRITICAL) LockSupport.unpark(thread)
    }

    /** Tells the receiver that the drive is over. Returns when it knows, or after a second. */
    suspend fun finish() {
        over = true
        LockSupport.unpark(thread)
        if (serving) for (i in 0 until 20) { if (!thread.isAlive) break; delay(50) }
        close()
    }

    override fun run() {
        while (running && !over) {
            try {
                // Closed while a receiver is there, so a second one is refused instead of left waiting.
                val line = hold(radio.door()).use { it.accept() }
                serving = true
                hold(line).use(::serve)
            } catch (_: IOException) {
                // Gone, not one of ours, or Bluetooth has just been switched off.
            } catch (e: RuntimeException) {
                // Bluetooth of some phones does that too. The drive has to go on.
                Log.e("miles", "second phone", e)
            }
            val served = serving
            serving = false
            if (served) onReceiver(null)
            if (!over) rest(if (served) AGAIN_S else NO_DOOR_S)
        }
    }

    /** What the receiver has confirmed. Read on a thread of its own, because reading cannot be limited in time. */
    private inner class Answers(line: Line) {
        @Volatile var number = NO_ANSWER
            private set
        @Volatile var time = seconds()
            private set
        @Volatile var ended = false
            private set

        init {
            thread(name = "miles-link-answers", isDaemon = true) {
                try {
                    while (true) {
                        val m = LinkFormat.read(line.input) as? Message.Answer ?: continue
                        // First the time: a wrong pair may only make the message look older.
                        time = seconds()
                        number = m.number
                        LockSupport.unpark(thread)
                    }
                } catch (_: IOException) {
                    // The line was closed, by either side.
                } catch (e: RuntimeException) { Log.e("miles", "second phone", e) }
                ended = true
                LockSupport.unpark(thread)
            }
        }
    }

    private fun serve(line: Line) {
        val answers = Answers(line)
        line.output.write(LinkFormat.bytes(hello))
        var greeted = false
        var number = 0
        var next = seconds()
        var warned: Long? = null
        while (running && !answers.ended) {
            val now = seconds()
            val last = answers.number
            if (now - answers.time > SILENCE_S) throw IOException("no answer")
            if (last != NO_ANSWER && !greeted) { greeted = true; onReceiver(line.name) }
            if (over) { sayGoodbye(line, answers, number + 1); return }
            val n = newest.get()
            val alarm = n?.moment?.alert?.takeIf { it.level == AlertLevel.CRITICAL }?.serial
            val due = now >= next && number - last < ON_THE_WAY
            if (!greeted || n == null || !(due || (alarm != null && alarm != warned))) {
                LockSupport.parkNanos(this, ((next - now).coerceIn(0.001, TICK_S) * 1e9).toLong())
                continue
            }
            warned = alarm
            number++
            // Nothing that is not known can get old.
            val age = if (n.time == NOTHING_YET) 0.0 else now - n.since
            line.output.write(LinkFormat.bytes(Message.State(number, last, millis(now - answers.time), millis(age), n.moment)))
            next = maxOf(next + TICK_S, now + TICK_S / 2)
        }
    }

    /** Bluetooth throws away what is still on its way when a line is closed. */
    private fun sayGoodbye(line: Line, answers: Answers, number: Int) {
        line.output.write(LinkFormat.bytes(Message.End(number)))
        val end = seconds() + GOODBYE_S
        while (running && !answers.ended && answers.number != number && seconds() < end) LockSupport.parkNanos(this, 10_000_000)
    }

    private fun millis(s: Double) = (s * 1000).coerceIn(0.0, 65_535.0).toInt()

    private companion object {
        const val TICK_S = 0.1
        /** States without an answer: enough for half a second there and back, too few to pile up in the radio. */
        const val ON_THE_WAY = 5
        const val SILENCE_S = 3.0
        const val GOODBYE_S = 0.5
        const val AGAIN_S = 0.2
        const val NO_DOOR_S = 5.0
        const val NO_ANSWER = -1
        const val NOTHING_YET = Double.NEGATIVE_INFINITY
    }
}
