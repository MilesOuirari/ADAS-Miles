package com.adasmiles.trip

import java.util.Locale

/** Text table that spreadsheets open correctly: German ones expect semicolons and decimal commas. */
internal class Csv(private val german: Boolean) {
    // Without this mark a common spreadsheet program shows broken umlauts.
    private val out = StringBuilder("\uFEFF")
    private val separator = if (german) ';' else ','

    fun row(cells: List<Any?>) {
        cells.forEachIndexed { i, cell ->
            if (i > 0) out.append(separator)
            when (cell) {
                null -> {}
                is Double -> out.append(number(cell))
                is Int, is Long -> out.append(cell)
                else -> out.append(quoted(harmless(cell.toString())))
            }
        }
        out.append("\r\n")
    }

    fun number(x: Double) = if (x.isFinite()) "%.1f".format(Locale.ROOT, x).let { if (german) it.replace('.', ',') else it } else ""

    override fun toString() = out.toString()

    private fun quoted(s: String) = if (s.any { it == separator || it == '"' || it == '\n' || it == '\r' || it == ',' || it == ';' }) "\"${s.replace("\"", "\"\"")}\"" else s

    companion object {
        private const val COMMANDS = "=+-@\t\r\n＝＋－＠"

        /** Text that a spreadsheet would run as a formula gets an apostrophe in front and stays text. */
        fun harmless(s: String): String {
            val first = s.firstOrNull { it != ' ' && it != '\u00A0' && it != '\u200B' && it != '\uFEFF' } ?: return s
            return if (first in COMMANDS) "'$s" else s
        }
    }
}
