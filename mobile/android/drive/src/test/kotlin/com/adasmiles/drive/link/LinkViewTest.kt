package com.adasmiles.drive.link

import com.adasmiles.contracts.Receiving
import com.adasmiles.contracts.SharedMoment
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** The rule that matters most: nothing older than a second is ever shown. Time is made up here. */
class LinkViewTest {
    private val view = LinkView()
    private fun moment(kmh: Int) = SharedMoment(speed = kmh / 3.6f)
    private fun showing(kmh: Int) = Receiving.Connected(moment(kmh))

    /** A greeting that was answered at [now]. */
    private fun greeted(now: Double) { view.opened(); view.answering(0, now) }
    private fun state(number: Int, kmh: Int = number, echo: Int = number - 1, held: Int = 100, age: Int = 0) = Message.State(number, echo, held, age, moment(kmh))

    @Test fun `a state is shown for a second and not a moment longer`() {
        assertEquals(Receiving.Connecting, view.state(0.0))
        greeted(100.0)
        assertEquals("connected, nothing known yet", Receiving.Connecting, view.state(100.0))
        view.take(state(1, 50), 100.1)
        assertEquals(showing(50), view.state(100.1))
        assertEquals(showing(50), view.state(101.09))
        assertEquals(1.0, view.until - 100.1, 1e-9)
        assertEquals("at once, not later", Receiving.Lost, view.state(101.1))
        assertEquals(Receiving.Lost, view.state(1e9))
    }

    @Test fun `the age it had over there counts too`() {
        greeted(100.0)
        view.take(state(1, 50, age = 700), 100.1)
        assertEquals(showing(50), view.state(100.39))
        assertEquals(Receiving.Lost, view.state(100.41))
        view.take(state(2, 51, echo = 0, held = 400, age = 1200), 100.5)
        assertEquals("older than a second on arrival", Receiving.Lost, view.state(100.5))
    }

    /** The radio was in a shadow and now delivers everything at once. Every message looks new, but is not. */
    @Test fun `messages that were stuck on the way are not shown`() {
        greeted(100.0)
        view.take(state(1), 100.1)
        view.answering(1, 100.1)
        assertEquals(Receiving.Lost, view.state(105.0))
        for (n in 2..4) {
            view.take(state(n, echo = 1, held = (n - 1) * 100), 105.0)
            view.answering(n, 105.0)
            assertEquals("message $n is five seconds old", Receiving.Lost, view.state(105.0))
        }
        view.take(state(5, 80, echo = 4, held = 30), 105.05)
        assertEquals("the first one after that is new", showing(80), view.state(105.05))
    }

    @Test fun `half a second on the way leaves half a second to show`() {
        greeted(100.0)
        view.take(state(1, held = 100), 100.6)
        assertEquals(showing(1), view.state(101.05))
        assertEquals(Receiving.Lost, view.state(101.15))
    }

    /** One phone has been on for a month, the other for a minute, and both crystals are a little off. */
    @Test fun `the clock of the other phone does not matter`() {
        for (start in listOf(0.0, 61.0, 3e6)) {
            val v = LinkView()
            v.opened(); v.answering(0, start)
            var now = start
            for (n in 1..200) {
                now += 0.1
                v.take(state(n, held = 100 + n % 2), now)
                assertEquals(showing(n), v.state(now))
                v.answering(n, now)
            }
            assertEquals(1.0, v.until - now, 0.01)
        }
    }

    /** As if the drive over there hung while its link goes on sending. */
    @Test fun `a frozen drive disappears although messages keep coming`() {
        greeted(0.0)
        var gone = -1
        for (n in 1..30) {
            view.take(state(n, 50, age = n * 100), n * 0.1)
            view.answering(n, n * 0.1)
            if (view.state(n * 0.1) == Receiving.Lost && gone < 0) gone = n
        }
        assertTrue("$gone", gone in 10..11)
    }

    /** A jump in the delay makes one message look old. What came before it was measured even earlier. */
    @Test fun `a message with a long way does not shorten the one before`() {
        greeted(10.0)
        view.take(state(1, 50), 10.1)
        view.answering(1, 10.1)
        view.take(state(2, 51, echo = 0, held = 100, age = 300), 10.9)
        assertEquals(showing(51), view.state(11.05))
        assertEquals(Receiving.Lost, view.state(11.11))
    }

    @Test fun `an answer nobody gave proves nothing`() {
        greeted(100.0)
        view.take(state(1, echo = 12), 100.1)
        assertEquals(Receiving.Connecting, view.state(100.1))
        view.take(state(2, echo = -1), 100.1)
        assertEquals(Receiving.Connecting, view.state(100.1))
        // The 16 last ones are remembered.
        for (n in 1..20) view.answering(n, 100.0 + n * 0.1)
        view.take(state(21, echo = 4, held = 0), 102.1)
        assertEquals(Receiving.Connecting, view.state(102.1))
        view.take(state(22, echo = 20, held = 100), 102.1)
        assertEquals(showing(22), view.state(102.1))
    }

    @Test fun `a message that comes twice or late changes nothing`() {
        greeted(100.0)
        view.take(state(5, echo = 0), 100.1)
        view.take(state(4, 99, echo = 0), 100.1)
        view.take(state(5, 99, echo = 0), 100.1)
        assertEquals(showing(5), view.state(100.1))
    }

    @Test fun `after the end nothing is left, a new drive appears by itself`() {
        greeted(100.0)
        view.take(state(1, 50), 100.1)
        view.ended()
        assertEquals("at once", Receiving.Ended, view.state(100.1))
        assertEquals(Receiving.Ended, view.state(500.0))
        greeted(600.0)
        assertEquals("until there is something", Receiving.Ended, view.state(600.0))
        view.take(state(1, 30), 600.1)
        assertEquals("numbers begin again", showing(30), view.state(600.1))
        assertEquals(Receiving.Lost, view.state(602.0))
    }

    @Test fun `another version says so until it fits`() {
        view.otherVersion("ADAS Miles 9.0")
        assertEquals(Receiving.WrongVersion("ADAS Miles 9.0"), view.state(5.0))
        greeted(6.0)
        view.take(state(1), 6.1)
        assertEquals(showing(1), view.state(6.1))
    }
}
