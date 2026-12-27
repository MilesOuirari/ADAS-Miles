package com.adasmiles.drive.link

import android.util.Log
import com.adasmiles.contracts.Receiving
import java.io.IOException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/** In the phone on the dashboard: holds the connection to the phone in the holder until it is closed. */
internal class LinkReceiver(
    private val radio: Radio, private val address: String, private val seconds: () -> Double, scope: CoroutineScope,
    private val onChange: (Receiving) -> Unit,
) : LinkThread("miles-link-receive") {
    private val view = LinkView()
    private var shown: Receiving? = null
    /** Last sign of life on an open line; null = there is none. */
    @Volatile private var heard: Double? = null

    private val watch = scope.launch {
        while (isActive) {
            show()
            if (heard?.let { seconds() - it > SILENCE_S } == true) { heard = null; letGo() }
            val left = (synchronized(view) { view.until } - seconds()) * 1000
            delay(if (left > 0 && left < WATCH_MS) left.toLong() + 1 else WATCH_MS)
        }
    }

    init { thread.start() }

    /** The state gets old by itself, therefore [watch] comes by here as well. */
    private inline fun show(change: LinkView.() -> Unit = {}) = synchronized(view) {
        view.change()
        val now = view.state(seconds())
        if (running && now != shown) { shown = now; onChange(now) }
    }

    override fun run() {
        var pause = FIRST_PAUSE_S
        while (running) {
            // It may be switched on any moment.
            if (!radio.ready.value) { rest(FIRST_PAUSE_S); continue }
            try {
                hold(radio.line(address)).use { line ->
                    line.open()
                    heard = seconds()
                    listen(line) { pause = FIRST_PAUSE_S }
                }
            } catch (_: IOException) {
                // Out of reach, not sending, or gone: the next try may be better.
            } catch (e: RuntimeException) {
                Log.e("miles", "second phone", e)
            } finally { heard = null }
            rest(pause)
            pause = (pause * 2).coerceAtMost(LONGEST_PAUSE_S)
        }
    }

    private fun listen(line: Line, onState: () -> Unit) {
        synchronized(view) { view.opened() }
        fun answer(number: Int) {
            synchronized(view) { view.answering(number, seconds()) }
            line.output.write(LinkFormat.bytes(Message.Answer(number)))
        }
        var app = ""
        while (running) {
            val m = try { LinkFormat.read(line.input) } catch (_: OtherVersion) { show { otherVersion(app) }; return }
            heard = seconds()
            when (m) {
                is Message.Hello -> {
                    app = "${m.app} ${m.appVersion}"
                    if (m.version == LinkFormat.VERSION) answer(0) else { show { otherVersion(app) }; return }
                }
                is Message.State -> { onState(); show { take(m, seconds()) }; answer(m.number) }
                is Message.End -> { onState(); show { ended() }; answer(m.number); return }
                is Message.Answer -> Unit
            }
        }
    }

    override fun close() {
        super.close()
        watch.cancel()
        // The last word: show() keeps silent from now on.
        synchronized(view) { onChange(Receiving.Idle) }
    }

    private companion object {
        const val SILENCE_S = 3.0
        const val FIRST_PAUSE_S = 0.5
        const val LONGEST_PAUSE_S = 8.0
        const val WATCH_MS = 50L
    }
}
