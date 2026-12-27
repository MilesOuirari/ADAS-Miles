package com.adasmiles.drive.storage

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.pdf.PdfDocument
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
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
    private val text = TextPaint(Paint.ANTI_ALIAS_FLAG).apply { textSize = 8.5f; color = INK; typeface = Typeface.create("sans-serif", Typeface.NORMAL) }
    private val small = TextPaint(text).apply { textSize = 7.5f; color = GRAY }
    private val bold = TextPaint(text).apply { typeface = Typeface.create("sans-serif", Typeface.BOLD) }
    private val head = TextPaint(bold).apply { textSize = 11f }
    private val title = TextPaint(bold).apply { textSize = 18f }
    private val line = Paint().apply { color = LINE; strokeWidth = 0.6f }
    private val fill = Paint().apply { color = SHADE }

    /** Something with a fixed height that is not torn apart at the end of a page. */
    private class Block(val height: Float, val draw: (Canvas, Float) -> Unit)

    /** Every page as a drawing of [WIDTH] x [HEIGHT]. */
    fun pages(r: LogbookSheet): List<(Canvas) -> Unit> {
        // The number of pages is printed on every page, so everything is arranged before it is drawn.
        val pages = arrange(r)
        return pages.mapIndexed { i, blocks ->
            { canvas ->
                var y = MARGIN
                for (b in blocks) { b.draw(canvas, y); y += b.height }
                val footer = r.page(i + 1, pages.size)
                canvas.drawText(r.title, MARGIN, HEIGHT - MARGIN + 14, small)
                canvas.drawText(footer, WIDTH - MARGIN - small.measureText(footer), HEIGHT - MARGIN + 14, small)
            }
        }
    }

    fun write(r: LogbookSheet, out: OutputStream) {
        val document = PdfDocument()
        try {
            pages(r).forEachIndexed { i, draw ->
                val page = document.startPage(PdfDocument.PageInfo.Builder(WIDTH, HEIGHT, i + 1).create())
                draw(page.canvas)
                document.finishPage(page)
            }
            document.writeTo(out)
        } finally { document.close() }
    }

    private fun arrange(r: LogbookSheet): List<List<Block>> {
        val pages = mutableListOf(mutableListOf<Block>())
        var used = 0f
        fun put(b: Block, repeated: Block? = null) {
            if (used + b.height > SPACE && pages.last().isNotEmpty()) {
                pages += mutableListOf<Block>()
                used = 0f
                if (repeated != null) { pages.last() += repeated; used += repeated.height }
            }
            pages.last() += b
            used += b.height
        }
        /** Space between two blocks; never the reason for another page. */
        fun space(height: Float) { if (used + height <= SPACE) put(gap(height)) }

        put(words(r.title, title, 6f))
        put(facts(r.facts))
        if (r.rows.isEmpty()) put(words(r.emptyText, text, 14f)) else {
            val header = row(r.columns, r.columns.map { it.title }, bold, shaded = true)
            put(header)
            for (row in r.rows) put(row(r.columns, row, text, shaded = false), header)
        }

        val sums = listOf(gap(16f), words(r.sumTitle, head, 4f), row(r.sumColumns, r.sumColumns.map { it.title }, bold, true, SUM_SHARE)) +
            r.sums.mapIndexed { i, s -> row(r.sumColumns, s, if (i == r.sums.lastIndex) bold else text, false, SUM_SHARE) }
        put(together(sums))
        if (r.remarks.isNotEmpty()) put(together(listOf(gap(10f)) + r.remarks.map { words(it, text, 2f) }))
        put(together(listOf(gap(12f), words(r.check, TextPaint(bold).apply { if (!r.intact) color = Color.rgb(176, 0, 32) }, 3f), words(r.notice, small, 0f))))
        put(together(listOf(gap(14f), words(r.historyTitle, head, 4f), words(r.historyText, small, 4f))))
        for ((name, versions) in r.history) {
            put(together(listOf(words(name, bold, 1f), words(versions.first(), text, 1f))))
            for (v in versions.drop(1)) put(words(v, text, 1f))
            space(5f)
        }
        return pages
    }

    private fun gap(height: Float) = Block(height) { _, _ -> }

    /** Moves to the next page as a whole; only for a few lines. */
    private fun together(parts: List<Block>) = Block(parts.sumOf { it.height.toDouble() }.toFloat()) { c, top ->
        var y = top
        for (p in parts) { p.draw(c, y); y += p.height }
    }

    private fun layout(s: String, p: TextPaint, width: Float, right: Boolean = false) =
        StaticLayout.Builder.obtain(s, 0, s.length, p, width.toInt().coerceAtLeast(1))
            .setAlignment(if (right) Layout.Alignment.ALIGN_OPPOSITE else Layout.Alignment.ALIGN_NORMAL).setIncludePad(false)
            // A row must fit on one page. The spreadsheet file holds longer texts in full.
            .setMaxLines(MAX_LINES).setEllipsize(TextUtils.TruncateAt.END).build()

    private fun Canvas.put(l: StaticLayout, x: Float, y: Float) { save(); translate(x, y); l.draw(this); restore() }

    private fun words(s: String, p: TextPaint, after: Float): Block {
        val l = layout(s, p, TEXT_WIDTH)
        return Block(l.height + after) { c, y -> c.put(l, MARGIN, y) }
    }

    private fun facts(facts: List<Pair<String, String>>): Block {
        val labels = facts.map { layout(it.first, small, FACT_LABEL) }
        val values = facts.map { layout(it.second, text, TEXT_WIDTH - FACT_LABEL) }
        val heights = facts.indices.map { maxOf(labels[it].height, values[it].height) + 2f }
        return Block(heights.sum() + 10f) { c, top ->
            var y = top
            for (i in facts.indices) { c.put(labels[i], MARGIN, y); c.put(values[i], MARGIN + FACT_LABEL, y); y += heights[i] }
        }
    }

    private fun row(columns: List<Column>, cells: List<String>, p: TextPaint, shaded: Boolean, share: Float = 1f): Block {
        val total = columns.sumOf { it.width.toDouble() }.toFloat()
        val width = TEXT_WIDTH * share
        val widths = columns.map { it.width / total * width }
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
        private const val MARGIN = 36f
        private const val TEXT_WIDTH = WIDTH - 2 * MARGIN
        private const val SPACE = HEIGHT - 2 * MARGIN
        private const val PAD = 3.5f
        private const val MAX_LINES = 35
        private const val FACT_LABEL = 90f
        private const val SUM_SHARE = 0.5f
        private val INK = Color.rgb(25, 28, 32)
        private val GRAY = Color.rgb(100, 106, 114)
        private val LINE = Color.rgb(205, 209, 214)
        private val SHADE = Color.rgb(238, 240, 243)
    }
}
