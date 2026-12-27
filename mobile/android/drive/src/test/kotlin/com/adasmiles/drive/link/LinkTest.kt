package com.adasmiles.drive.link

import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.SharedMoment
import java.io.IOException
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.CountDownLatch
import kotlin.concurrent.thread
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** Both ends with their real threads and real time, joined by a cable that is slow, cut or full of noise. */
@RunWith(RobolectricTestRunner::class)
class LinkTest {
    private val air = Air()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val hello = Message.Hello(LinkFormat.VERSION, "ADAS Miles", "1.0")
    private val names = CopyOnWriteArrayList<String?>()
    private val seen = CopyOnWriteArrayList<Pair<Double, Receiving>>()
    private var sender: LinkSender? = null
    private var receiver: LinkReceiver? = null
    @Volatile private var driving = false

    private fun now() = System.nanoTime() * 1e-9
    private val last get() = seen.lastOrNull()?.second
    private val speed get() = (last as? Receiving.Connected)?.moment?.speed

    private fun holder(hi: Message.Hello = hello) = air.doors.let { before ->
        LinkSender(air.holder, hi, ::now) { names += it }.also { sender = it; if (air.holder.ready.value) until("the door is open") { air.doors > before } }
    }
    /** Its clock is far away from that of the holder. */
    private fun dashboard() = LinkReceiver(air.dashboard, "Holder", { now() + 1e6 }, scope) { seen += now() to it }.also { receiver = it }

    /** The drive: a new speed twenty times per second. Its value is the time, so a test can tell how old it is. */
    private val start = now()
    private fun drive(alert: () -> Alert = { Alert.None }) {
        driving = true
        thread { while (driving) { sender?.offer(SharedMoment(speed = (now() - start).toFloat(), alert = alert()), now()); Thread.sleep(50) } }
    }

    private fun until(what: String, seconds: Double = 5.0, done: () -> Boolean) {
        val end = now() + seconds
        while (!done()) { if (now() > end) throw AssertionError("never: $what; last ${seen.takeLast(3)}"); Thread.sleep(1) }
    }

    private fun connected() { holder(); drive(); dashboard(); until("connected") { speed != null } }

    @After fun end() {
        driving = false
        sender?.close(); receiver?.close(); scope.cancel()
        until("no thread is left") { Thread.getAllStackTraces().keys.none { it.name.startsWith("miles-link") } }
    }

    @Test fun `ten times per second the newest state arrives`() {
        connected()
        assertEquals(listOf<String?>("Dashboard"), names)
        val from = seen.size
        Thread.sleep(2000)
        val got = seen.subList(from, seen.size).toList()
        assertTrue("${got.size} in two seconds", got.size in 14..22)
        for ((t, r) in got) {
            val age = t - start - (r as Receiving.Connected).moment.speed!!
            assertTrue("$age s old", age in -0.001..0.3)
        }
    }

    @Test fun `a critical warning does not wait for the next state`() {
        holder(); dashboard()
        sender!!.offer(SharedMoment(speed = 1f), 1.0)
        until("connected") { speed != null }
        val ways = (1..12).map { n ->
            Thread.sleep(230L + n * 7)
            val t = now()
            sender!!.offer(SharedMoment(speed = 2f, alert = Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, n.toLong(), 0)), 1.0 + n)
            until("warning $n") { (last as? Receiving.Connected)?.moment?.alert?.serial == n.toLong() }
            now() - t
        }
        // With the next state it would be half a tick, 50 ms, on average.
        assertTrue("$ways", ways.sorted()[ways.size / 2] < 0.03)
    }

    @Test fun `an older reading does not take a warning back`() {
        holder(); dashboard()
        sender!!.offer(SharedMoment(speed = 1f), 10.0)
        until("connected") { speed != null }
        val crash = Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, 1, 0)
        sender!!.offer(SharedMoment(speed = 2f, alert = crash), 11.0)
        sender!!.offer(SharedMoment(speed = 3f), 10.95)
        Thread.sleep(250)
        assertEquals(crash, (last as Receiving.Connected).moment.alert)
        sender!!.offer(SharedMoment(speed = 4f), 11.05)
        until("the next one does") { speed == 4f }
    }

    @Test fun `when the drive hangs its last state disappears after a second`() {
        connected()
        driving = false
        Thread.sleep(60)
        val measured = start + speed!!
        until("lost") { last == Receiving.Lost }
        assertEquals(1.0, seen.last().first - measured, 0.15)
        // It also comes back.
        drive()
        until("again", 1.0) { speed != null }
        assertEquals("on the same connection", 1, air.cables.size)
    }

    @Test fun `before the first reading nothing is known, and that does not get old`() {
        holder(); sender!!.offer(SharedMoment(), null)
        dashboard()
        until("connected") { last == Receiving.Connected(SharedMoment()) }
        Thread.sleep(1500)
        assertEquals(Receiving.Connected(SharedMoment()), last)
    }

    @Test fun `a lost link is said within a second and joined again by itself`() {
        connected()
        val t = now()
        air.near = false
        air.cable.cut()
        until("lost", 1.3) { last == Receiving.Lost }
        assertTrue("${now() - t}", now() - t in 0.7..1.25)
        until("the holder knows") { names.last() == null }
        Thread.sleep(1500)
        assertEquals("said once, and nothing else", Receiving.Lost, last)
        air.near = true
        until("again", 4.5) { speed != null }
        assertEquals(2, air.cables.size)
        until("its name") { names.last() == "Dashboard" }
    }

    @Test fun `after a short break it goes on by itself`() {
        connected()
        air.cable.cut()
        until("the next connection", 2.0) { air.cables.size == 2 }
        val again = now() - start
        until("and it works", 2.0) { (speed ?: 0f) > again }
    }

    @Test fun `half a message shows nothing wrong`() {
        connected()
        air.cable.cutAfter(20)
        until("again", 3.0) { air.cables.size == 2 && names.last() != null }
        Thread.sleep(300)
        assertTrue(speed != null)
        assertTrue(seen.all { (_, r) -> r !is Receiving.Connected || r.moment.speed!! in 0f..(now() - start).toFloat() })
    }

    @Test fun `noise ends the connection, not the app`() {
        connected()
        air.cable.disturb(ByteArray(300) { (it * 37).toByte() })
        until("the next connection", 3.0) { air.cables.size == 2 && names.last() != null }
        val again = now() - start
        until("and it works") { (speed ?: 0f) > again }
        assertFalse(seen.any { it.second is Receiving.WrongVersion })
    }

    /** Otherwise the dashboard would take its own answer lying there for a slow way, and hide good states. */
    @Test fun `the holder says how long an answer lay with it`() {
        holder()
        sender!!.offer(SharedMoment(speed = 1f), 1.0)
        air.dashboard.line("Holder").use { line ->
            line.open()
            assertTrue(LinkFormat.read(line.input) is Message.Hello)
            var answered = now()
            line.output.write(LinkFormat.bytes(Message.Answer(0)))
            val ways = (1..9).map { n ->
                val m = LinkFormat.read(line.input) as Message.State
                val way = now() - answered - m.heldMs / 1000.0
                assertEquals(n - 1, m.echo)
                answered = now()
                line.output.write(LinkFormat.bytes(Message.Answer(n)))
                way
            }
            assertTrue("$ways", ways.all { it > -0.001 } && ways.sorted()[4] < 0.03)
        }
    }

    @Test fun `a holder that says nothing is called again`() {
        val door = air.holder.door()
        thread { try { while (true) door.accept() } catch (_: IOException) { } }
        val t = now()
        dashboard()
        try { until("the second call", 6.0) { air.cables.size == 2 } } finally { door.close() }
        assertTrue("${now() - t}", now() - t > 3)
    }

    @Test fun `a door that opens just when the drive ends is closed again`() {
        val known = CountDownLatch(1)
        val slow = object : Radio by air.holder {
            override fun door(): Door { known.await(); return air.holder.door().also { sender!!.close() } }
        }
        sender = LinkSender(slow, hello, ::now) { names += it }
        known.countDown()
        until("the thread is gone") { Thread.getAllStackTraces().keys.none { it.name.startsWith("miles-link") } }
        assertFalse(air.listening())
    }

    @Test fun `a Bluetooth that throws strange errors does not end the app`() {
        val before = Thread.getDefaultUncaughtExceptionHandler()
        val crashes = CopyOnWriteArrayList<Throwable>()
        Thread.setDefaultUncaughtExceptionHandler { _, e -> crashes += e }
        try {
            connected()
            air.cable.faulty = true
            until("the next connection", 3.0) { air.cables.size == 2 && names.last() != null }
            assertEquals(emptyList<Throwable>(), crashes)
        } finally { Thread.setDefaultUncaughtExceptionHandler(before) }
    }

    /** In a radio shadow of a bridge full of cars: everything stops, later it all comes at once. */
    @Test fun `what was stuck in the radio is never shown`() {
        connected()
        air.cable.stuck = true
        until("lost", 1.4) { last == Receiving.Lost }
        Thread.sleep(700)
        val from = seen.size
        val released = now()
        air.cable.stuck = false
        until("again") { speed != null }
        for ((t, r) in seen.drop(from)) if (r is Receiving.Connected) assertTrue("${t - start - r.moment.speed!!} s old", t - start - r.moment.speed!! < 0.5)
        assertTrue("${now() - released}", now() - released < 1.0)
        assertEquals("the connection was kept", 1, air.cables.size)
    }

    @Test fun `a slow way is counted, one of more than a second shows nothing`() {
        air.way = 300
        connected()
        Thread.sleep(1000)
        // There and back 600 ms: 400 are left, enough until the next one.
        assertTrue(speed != null)
        for ((t, r) in seen) if (r is Receiving.Connected) assertTrue(t - start - r.moment.speed!! < 1.0)
        air.cable.way = 800
        until("too late now", 3.0) { last == Receiving.Lost }
        val from = seen.size
        Thread.sleep(1500)
        assertEquals("not for a moment", 0, seen.drop(from).count { it.second is Receiving.Connected })
    }

    /** The app on the dashboard hangs. The phone in the holder must not notice anything. */
    @Test fun `a receiver that does not read costs the drive nothing`() {
        air.room = 60
        holder()
        val mute = air.dashboard.line("Holder").apply { open() }
        val times = (1..2000).map { n ->
            val t = System.nanoTime()
            sender!!.offer(SharedMoment(speed = n.toFloat(), alert = Alert(AlertKind.CLOSING_IN, AlertLevel.CRITICAL, n.toLong(), 0)), n.toDouble())
            if (n % 10 == 0) Thread.sleep(1)
            (System.nanoTime() - t) * 1e-6
        }
        assertTrue("${times.sorted()[1980]} ms", times.sorted()[1980] < 50)
        assertTrue("nothing piles up: ${air.cable.waiting}", air.cable.waiting <= 60)
        assertEquals("a phone that never answers is no receiver", emptyList<String?>(), names)
        until("it is dropped and the place is free", 4.0) { air.listening() }
        mute.close()
        dashboard()
        until("the next one gets in") { names.isNotEmpty() && last != null }
        assertEquals("what was measured long ago is not shown", Receiving.Connecting, last)
        sender!!.offer(SharedMoment(speed = 5f), 3000.0)
        until("new") { speed == 5f }
    }

    @Test fun `a receiver that answers late gets few states, but new ones`() {
        holder(); drive()
        val line = air.dashboard.line("Holder").apply { open() }
        fun read() = LinkFormat.read(line.input)
        fun answer(n: Int) = line.output.write(LinkFormat.bytes(Message.Answer(n)))
        assertEquals(hello, read())
        answer(0)
        var number = 0
        repeat(4) {
            Thread.sleep(700)
            assertTrue("not more than five wait", air.cable.waiting <= 5 * 60)
            repeat(5) { number = (read() as Message.State).number }
            answer(number)
            Thread.sleep(20)
            val s = read() as Message.State
            assertTrue("the first one after a pause is new", now() - start - s.moment.speed!! < 0.3)
            answer(s.number)
            number = s.number
        }
    }

    @Test fun `the end of the drive is told and waits for the answer`() {
        air.way = 30
        connected()
        driving = false
        val t = now()
        runBlocking { sender!!.finish() }
        assertTrue("${now() - t}", now() - t < 1.2)
        assertEquals(Receiving.Ended, last)
        assertFalse(air.listening())
        assertEquals(null, names.last())
        // The next drive.
        holder(); drive()
        until("the new drive", 5.0) { speed != null }
        assertEquals("nothing in between", 0, seen.dropWhile { it.second != Receiving.Ended }.count { it.second == Receiving.Lost })
    }

    @Test fun `a drive ends in time, whether somebody listens or not`() {
        holder()
        val t = now()
        runBlocking { sender!!.finish() }
        assertTrue("nobody came: ${now() - t}", now() - t < 0.3)
        holder()
        val mute = air.dashboard.line("Holder").apply { open() }
        until("in") { air.cables.size == 1 }
        Thread.sleep(50)
        val u = now()
        runBlocking { sender!!.finish() }
        assertTrue("nobody answers: ${now() - u}", now() - u < 1.8)
        mute.close()
    }

    @Test fun `another version is said, with its name, and not taken for a lost link`() {
        holder(hello.copy(version = 2, appVersion = "9.1")); drive()
        dashboard()
        until("said") { last == Receiving.WrongVersion("ADAS Miles 9.1") }
        Thread.sleep(1500)
        assertEquals(Receiving.WrongVersion("ADAS Miles 9.1"), last)
        assertTrue("nobody was connected", names.all { it == null })
        sender!!.close()
        holder()
        until("after the update", 8.0) { speed != null }
    }

    @Test fun `a second receiver is refused while one is there`() {
        connected()
        assertFalse(air.listening())
        val error = runCatching { air.dashboard.line("Holder").open() }.exceptionOrNull()
        assertEquals("refused", error?.message)
        receiver!!.close()
        until("free again") { air.listening() }
    }

    @Test fun `the pauses grow while the other phone is not there`() {
        dashboard()
        Thread.sleep(4000)
        // At 0, 0.5, 1.5 and 3.5 s.
        assertEquals(4, air.calls)
        assertEquals(listOf<Receiving>(Receiving.Connecting), seen.map { it.second })
    }

    @Test fun `without Bluetooth nobody calls, and it begins when it is switched on`() {
        air.dashboard.ready.value = false
        dashboard()
        holder(); drive()
        Thread.sleep(1200)
        assertEquals(0, air.calls)
        air.dashboard.ready.value = true
        until("connected", 1.5) { speed != null }
    }

    @Test fun `without a door the holder does not try all the time`() {
        air.holder.ready.value = false
        holder()
        Thread.sleep(1000)
        assertEquals(0, air.doors)
        assertTrue(names.isEmpty())
    }

    @Test fun `after closing nothing is shown and nothing reported any more`() {
        connected()
        receiver!!.close()
        assertEquals(Receiving.Idle, last)
        val n = seen.size
        Thread.sleep(300)
        assertEquals(n, seen.size)
    }

    @Test fun `closing while the connection is being made ends it`() {
        repeat(200) {
            holder(); dashboard()
            Thread.sleep(0, (it * 5000) % 999_999)
            receiver!!.close(); sender!!.close()
        }
        until("no door is left open") { !air.listening() }
    }
}
