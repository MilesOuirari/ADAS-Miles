package com.adasmiles.drive.accident

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.text.TextPaint
import com.adasmiles.drive.storage.Block
import com.adasmiles.drive.storage.Paper
import com.adasmiles.drive.storage.Paper.Companion.MARGIN
import com.adasmiles.drive.storage.put
import java.io.File
import java.io.OutputStream
import kotlin.math.sqrt

/** One thing to know. Without [value] there is an empty line to fill in by hand. */
internal class Entry(
    val label: String, val value: String,
    /** Takes the whole width. Two others stand beside each other. */
    val wide: Boolean = false,
    /** Free text of any length; empty, it leaves room for so many lines. */
    val lines: Int = 1,
)

internal class Part(val title: String, val entries: List<Entry>)

/** Content of the report, already in the language of the reader. */
internal class AccidentSheet(
    val title: String, val parts: List<Part>,
    val photosTitle: String, val photos: List<File>, val photo: (Int) -> String,
    val notice: String,
    val page: (Int, Int) -> String,
)

/** Draws an [AccidentSheet] on upright A4 pages. */
internal class AccidentPdf {
    private val paper = Paper(WIDTH, HEIGHT)
    private val value = TextPaint(paper.text).apply { textSize = 10f }
    private val smooth = Paint(Paint.FILTER_BITMAP_FLAG)

    /** Every page as a drawing of [WIDTH] x [HEIGHT]. */
    fun pages(s: AccidentSheet): List<(Canvas) -> Unit> = paper.drawings(arrange(s), s.title, s.page)

    fun write(s: AccidentSheet, out: OutputStream) = paper.write(pages(s), out)

    private fun arrange(s: AccidentSheet): Paper.Pages = with(paper) {
        val pages = Pages()
        pages.put(words(s.title, title, 8f))
        for (part in s.parts) section(pages, part.title, rows(part.entries))
        val photos = photos(s)
        if (photos.isNotEmpty()) section(pages, s.photosTitle, photos)
        pages.put(together(listOf(gap(10f), words(s.notice, small, 0f))))
        pages
    }

    /** The heading never stands alone at the end of a page. */
    private fun Paper.section(pages: Paper.Pages, title: String, blocks: List<Block>) {
        val heading = layout(title, head, textWidth - 2 * PAD, maxLines = 2)
        val bar = Block(heading.height + 2 * PAD + 6f) { c, y ->
            c.drawRect(MARGIN, y, MARGIN + textWidth, y + heading.height + 2 * PAD, fill)
            c.put(heading, MARGIN + PAD, y + PAD)
        }
        pages.put(together(listOf(bar, blocks.first())))
        for (b in blocks.drop(1)) pages.put(b)
        pages.space(8f)
    }

    private fun Paper.rows(entries: List<Entry>): List<Block> = buildList {
        val waiting = mutableListOf<Entry>()
        fun flush() { if (waiting.isNotEmpty()) add(row(waiting.toList())); waiting.clear() }
        for (e in entries) {
            if (e.wide || e.lines > 1) { flush(); if (e.lines > 1) addAll(long(e)) else add(row(listOf(e), wide = true)) }
            else { waiting += e; if (waiting.size == 2) flush() }
        }
        flush()
    }

    /** Label, value and a line below, as on a form. */
    private fun Paper.row(entries: List<Entry>, wide: Boolean = false): Block {
        val width = if (wide) textWidth else (textWidth - BETWEEN) / 2
        val labels = entries.map { layout(it.label, small, width - 2 * PAD, maxLines = 1) }
        val values = entries.map { layout(it.value, value, width - 2 * PAD) }
        val height = maxOf(values.maxOf { it.height }.toFloat(), WRITING) + labels[0].height + 3f
        return Block(height + 5f) { c, y ->
            for (i in entries.indices) {
                val x = MARGIN + i * (width + BETWEEN)
                c.put(labels[i], x + PAD, y)
                c.put(values[i], x + PAD, y + height - 2f - values[i].height)
                c.drawLine(x, y + height, x + width, y + height, line)
            }
        }
    }

    /** A long text in pieces, so it can go on at the next page. Nothing is cut off. */
    private fun Paper.long(e: Entry): List<Block> {
        val label = words(e.label, small, 2f, PAD)
        if (e.value.isBlank()) return listOf(together(listOf(label) + List(e.lines) {
            Block(WRITING + 4f) { c, y -> c.drawLine(MARGIN, y + WRITING, MARGIN + textWidth, y + WRITING, line) }
        } + gap(2f)))
        val all = layout(e.value, value, textWidth - 2 * PAD, maxLines = Int.MAX_VALUE)
        val pieces = (0 until all.lineCount).chunked(PIECE).map { words(e.value.substring(all.getLineStart(it.first()), all.getLineEnd(it.last())).trimEnd('\n'), value, 0f, PAD) }
        return listOf(together(listOf(label, pieces.first()))) + pieces.drop(1) + gap(6f)
    }

    private fun Paper.photos(s: AccidentSheet): List<Block> {
        val width = (textWidth - BETWEEN) / 2
        // The document holds all pictures until it is written: the more there are, the smaller each of them.
        val side = sqrt(PIXELS / 0.75f / s.photos.size.coerceAtLeast(1)).toInt().coerceIn(MIN_SIDE, MAX_SIDE)
        return s.photos.withIndex().chunked(2).map { pair ->
            val shapes = pair.map { (_, file) -> Photos.shape(file)?.let { fit(it, width) } }
            val captions = pair.map { (i, _) -> layout(s.photo(i + 1), small, width, maxLines = 1) }
            val high = shapes.maxOf { it?.second ?: 0f }
            Block(high + captions[0].height + 12f) { c, y ->
                for ((k, item) in pair.withIndex()) {
                    val x = MARGIN + k * (width + BETWEEN)
                    c.put(captions[k], x, y)
                    val (w, h) = shapes[k] ?: continue
                    val top = y + captions[k].height + 2f
                    Photos.read(item.value, side)?.let { c.drawBitmap(it, null, RectF(x, top, x + w, top + h), smooth) }
                }
            }
        }
    }

    /** Width and height within a square of [side]. */
    private fun fit(shape: Float, side: Float) = if (shape >= 1) side to side / shape else side * shape to side

    companion object {
        // A4 in points of 1/72 inch
        const val WIDTH = 595
        const val HEIGHT = 842
        private const val PAD = 3.5f
        private const val BETWEEN = 14f
        /** Height that a pen needs. */
        private const val WRITING = 14f
        private const val PIECE = 4
        /** Of all photos together: about 36 MB of memory, and a file that still fits into an e-mail. */
        private const val PIXELS = 9_000_000f
        private const val MAX_SIDE = 1000
        private const val MIN_SIDE = 400
    }
}
