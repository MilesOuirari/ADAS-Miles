package com.adasmiles.drive.storage

import android.graphics.Canvas
import android.graphics.Color
import android.text.TextPaint
import com.adasmiles.drive.storage.Paper.Companion.MARGIN
import java.io.OutputStream

/** One column of a table. Widths are shares of the page. */
internal class Column(val title: String, val width: Float, val right: Boolean = false)

/** Content of the logbook, already in the language of the reader. */
internal class LogbookSheet(
    val title: String,
    /** Label and value, shown below the title. */
    val facts: List<Pair<String, String>>,
    val columns: List<Column>, val rows: List<List<String>>,
    /** Shown instead of the table when it has no rows. */
    val emptyText: String,
    val sumTitle: String, val sumColumns: List<Column>, val sums: List<List<String>>,
    /** Short lines below the totals. */
    val remarks: List<String>,
    val historyTitle: String, val historyText: String,
    /** Heading of an entry, then one line per version. */
    val history: List<Pair<String, List<String>>>,
    /** Result of checking the chain of entries. */
    val check: String, val intact: Boolean,
    /** What the reader must not expect from this document. */
    val notice: String,
    val page: (Int, Int) -> String,
)

/** Draws a [LogbookSheet] on A4 pages in landscape format. */
internal class LogbookPdf {
    private val paper = Paper(WIDTH, HEIGHT)

    /** Every page as a drawing of [WIDTH] x [HEIGHT]. */
    fun pages(r: LogbookSheet): List<(Canvas) -> Unit> = paper.drawings(arrange(r), r.title, r.page)

    fun write(r: LogbookSheet, out: OutputStream) = paper.write(pages(r), out)

    private fun arrange(r: LogbookSheet): Paper.Pages = with(paper) {
        val pages = Pages()
        pages.put(words(r.title, title, 6f))
        pages.put(facts(r.facts))
        if (r.rows.isEmpty()) pages.put(words(r.emptyText, text, 14f)) else {
            val header = row(r.columns, r.columns.map { it.title }, bold, shaded = true)
            pages.put(header)
            for (row in r.rows) pages.put(row(r.columns, row, text, shaded = false), header)
        }

        val sums = listOf(gap(16f), words(r.sumTitle, head, 4f), row(r.sumColumns, r.sumColumns.map { it.title }, bold, true, SUM_SHARE)) +
            r.sums.mapIndexed { i, s -> row(r.sumColumns, s, if (i == r.sums.lastIndex) bold else text, false, SUM_SHARE) }
        pages.put(together(sums))
        if (r.remarks.isNotEmpty()) pages.put(together(listOf(gap(10f)) + r.remarks.map { words(it, text, 2f) }))
        pages.put(together(listOf(gap(12f), words(r.check, TextPaint(bold).apply { if (!r.intact) color = Color.rgb(176, 0, 32) }, 3f), words(r.notice, small, 0f))))
        pages.put(together(listOf(gap(14f), words(r.historyTitle, head, 4f), words(r.historyText, small, 4f))))
        for ((name, versions) in r.history) {
            pages.put(together(listOf(words(name, bold, 1f), words(versions.first(), text, 1f))))
            for (v in versions.drop(1)) pages.put(words(v, text, 1f))
            pages.space(5f)
        }
        pages
    }

    private fun Paper.facts(facts: List<Pair<String, String>>): Block {
        val labels = facts.map { layout(it.first, small, FACT_LABEL) }
        val values = facts.map { layout(it.second, text, textWidth - FACT_LABEL) }
        val heights = facts.indices.map { maxOf(labels[it].height, values[it].height) + 2f }
        return Block(heights.sum() + 10f) { c, top ->
            var y = top
            for (i in facts.indices) { c.put(labels[i], MARGIN, y); c.put(values[i], MARGIN + FACT_LABEL, y); y += heights[i] }
        }
    }

    private fun Paper.row(columns: List<Column>, cells: List<String>, p: TextPaint, shaded: Boolean, share: Float = 1f): Block {
        val total = columns.sumOf { it.width.toDouble() }.toFloat()
        val width = textWidth * share
        val widths = columns.map { it.width / total * width }
        // Longer texts are cut off here; the spreadsheet file holds them in full.
        val texts = columns.indices.map { layout(cells[it], p, widths[it] - 2 * PAD, columns[it].right) }
        val height = texts.maxOf { it.height } + 2 * PAD
        return Block(height) { c, y ->
            if (shaded) c.drawRect(MARGIN, y, MARGIN + width, y + height, fill)
            var x = MARGIN
            for (i in texts.indices) { c.put(texts[i], x + PAD, y + PAD); x += widths[i] }
            c.drawLine(MARGIN, y + height, MARGIN + width, y + height, line)
        }
    }

    companion object {
        // A4 in points of 1/72 inch
        const val WIDTH = 842
        const val HEIGHT = 595
        private const val PAD = 3.5f
        private const val FACT_LABEL = 90f
        private const val SUM_SHARE = 0.5f
    }
}
