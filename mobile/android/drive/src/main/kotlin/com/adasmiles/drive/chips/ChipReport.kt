package com.adasmiles.drive.chips

import android.content.res.Resources
import com.adasmiles.drive.R
import com.adasmiles.engine.Networks
import java.util.Locale

/** The result of "Measure this phone" as plain text that can be sent to us. */
internal class ChipReport(private val words: Resources) {
    fun text(phone: List<Pair<Int, String>>, trials: List<Networks.Trial>, together: List<String>, messages: List<String>): String = buildString {
        for ((name, value) in phone) appendLine("${words.getString(name)}: $value")
        for ((net, ways) in trials.groupBy { it.net }) {
            appendLine().appendLine(net)
            for (t in ways) appendLine("  " + t.way.padEnd(9) + if (t.problem.isEmpty()) worked(t) else words.getString(R.string.chips_refused, t.problem) + opened(t))
        }
        if (together.isNotEmpty()) {
            appendLine().appendLine(words.getString(R.string.chips_together))
            together.forEach { appendLine("  $it") }
        }
        if (messages.isNotEmpty()) {
            appendLine().appendLine(words.getString(R.string.chips_messages))
            messages.forEach { appendLine("  $it") }
        }
    }.trimEnd()

    private fun worked(t: Networks.Trial) = words.getString(R.string.chips_worked, n(t.ms), n(t.firstMs), n(t.openMs), n(t.error)) +
        if (t.chosen) " " + words.getString(R.string.chips_chosen) else ""

    /** How far it came before it was refused. */
    private fun opened(t: Networks.Trial) = if (t.openMs > 0) " (" + words.getString(R.string.chips_worked, n(t.ms), n(t.firstMs), n(t.openMs), n(t.error)) + ")" else ""

    private fun n(v: Float) = if (v >= 100) "%.0f".format(Locale.ROOT, v) else "%.2f".format(Locale.ROOT, v)

    companion object {
        /** Lines of the runtime, of the drivers and of a crash. Nothing else of the app may get into the report. */
        private val FROM = Regex("""^[WEF]/(litert|tflite|tensorflow|Qnn\w*|QNN\w*|adsprpc|cdsprpc|fastrpc|Neuron\w*|neuron\w*|OpenCL|Adreno\w*|mali\w*|libc|linker|DEBUG)\s*:|^E/MilesCore\s*: net:""", RegexOption.IGNORE_CASE)
        private const val MOST = 40

        fun useful(log: List<String>): List<String> = log.filter { FROM.containsMatchIn(it) }.map { it.take(240) }.distinct().takeLast(MOST)
    }
}
