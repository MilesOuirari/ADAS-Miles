package com.adasmiles.drive.chips

import android.content.res.Resources
import com.adasmiles.drive.R
import com.adasmiles.engine.Networks
import java.util.Locale

/**
 * What "Measure this phone" collects on its way, because later the log has forgotten it. `begin`: how warm the phone was,
 * `before`: what was known about the chips, for example that one of them crashed in a drive.
 */
internal class ChipRecord(val begin: String, val before: List<Networks.Trial> = emptyList()) {
    var drivers = emptyList<String>()
    /** How warm the phone was after each network, in the order of the measurement. */
    val warmth = linkedMapOf<String, String>()
    private val said = linkedMapOf<String, LinkedHashSet<String>>()

    fun note(network: String, now: String, log: List<String>) {
        warmth[network] = now
        var owner = ""
        for (line in log) {
            BEGIN.find(line)?.let { owner = it.groupValues[2] + " " + it.groupValues[1] }
            if (FROM.containsMatchIn(line)) said.getOrPut(owner, ::linkedSetOf) += line.take(LONGEST)
        }
    }

    /** By network and chip. Of many lines the first ones tell the reason and the last ones the end. */
    fun messages(): Map<String, List<String>> = said.mapValues { (_, all) ->
        if (all.size <= 2 * EACH) all.toList() else all.take(EACH) + "... ${all.size - 2 * EACH} more" + all.toList().takeLast(EACH)
    }

    companion object {
        /**
         * Lines of the runtime, of the drivers and of a crash, from a crash only its reason and its place.
         * Nothing else of the app may get into the report.
         */
        private val FROM = Regex(
            """^[WEF]/(litert|tflite|tensorflow|Qnn\w*|QNN\w*|adsprpc|cdsprpc|fastrpc|Neuron\w*|neuron\w*|OpenCL|Adreno\w*|mali\w*|libc|linker)\s*:|""" +
                """^F/DEBUG\s*:\s*(signal |Abort message|#\d)|^E/MilesCore\s*: net:""", RegexOption.IGNORE_CASE,
        )
        private val BEGIN = Regex("""^I/MilesCore\s*: net: (.+) begins with (?:.*/)?([^/]+)$""")
        private val SAID = Regex("""^I/MilesCore\s*: net: (.*)$""")
        private const val LONGEST = 240
        private const val EACH = 10

        /** The process died while it asked the drivers: what it had found out by then stands in the log. */
        fun saidBeforeTheEnd(log: List<String>): List<String> {
            val own = log.mapNotNull { SAID.find(it)?.groupValues?.get(1) }
            return own.drop(own.indexOfLast { it.startsWith("chip: ") }.coerceAtLeast(0)) + "the process ended here"
        }
    }
}

/** The result of "Measure this phone" as plain text that can be sent to us. A fault must be found with it from a distance. */
internal class ChipReport(private val words: Resources) {
    fun text(phone: List<Pair<Int, String>>, record: ChipRecord, trials: List<Networks.Trial>, together: List<String>): String = buildString {
        for ((name, value) in phone) appendLine("${words.getString(name)}: $value")
        part(R.string.chips_drivers, record.drivers)
        part(R.string.chips_before, record.before.filter { it.problem.isNotEmpty() }.map { "${it.net} ${it.way}: ${it.problem}" })
        var warm = record.begin
        for ((net, ways) in trials.groupBy { it.net }) {
            val now = record.warmth[net.removeSuffix(".tflite")] ?: warm
            appendLine().appendLine("$net ($warm -> $now)")
            warm = now
            for (t in ways) appendLine("  " + t.way.padEnd(9) + if (t.problem.isEmpty()) worked(t) else words.getString(R.string.chips_refused, t.problem) + opened(t))
        }
        part(R.string.chips_together, together + listOfNotNull(record.warmth[ChipLab.TOGETHER]?.let { "$warm -> $it" }.takeIf { together.isNotEmpty() }))
        part(R.string.chips_messages, record.messages().flatMap { (owner, lines) -> listOfNotNull(owner.ifEmpty { null }) + lines.map { "  $it" } })
    }.trimEnd()

    private fun StringBuilder.part(name: Int, lines: List<String>) {
        if (lines.isEmpty()) return
        appendLine().appendLine(words.getString(name))
        lines.forEach { appendLine("  $it") }
    }

    private fun worked(t: Networks.Trial) = listOfNotNull(
        words.getString(R.string.chips_worked, n(t.ms), n(t.firstMs), n(t.openMs), n(t.error)),
        if (t.againMs > 0) words.getString(R.string.chips_again, n(t.againMs)) else null,
        if (t.ownMb > 0 || t.phoneMb > 0) words.getString(R.string.chips_memory, "%.0f".format(Locale.ROOT, t.ownMb), "%.0f".format(Locale.ROOT, t.phoneMb)) else null,
    ).joinToString() + if (t.chosen) " " + words.getString(R.string.chips_chosen) else ""

    /** How far it came before it was refused. */
    private fun opened(t: Networks.Trial) = if (t.openMs > 0) " (" + worked(t) + ")" else ""

    private fun n(v: Float) = if (v >= 100) "%.0f".format(Locale.ROOT, v) else "%.2f".format(Locale.ROOT, v)
}
