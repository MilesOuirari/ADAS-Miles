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

/** Something with a fixed height that is not torn apart at the end of a page. */
internal class Block(val height: Float, val draw: (Canvas, Float) -> Unit)

/** What all documents have in common: letters, colours, lines, and how blocks fall onto pages. Sizes in points of 1/72 inch. */
internal class Paper(val width: Int, val height: Int) {
    val text = TextPaint(Paint.ANTI_ALIAS_FLAG).apply { textSize = 8.5f; color = INK; typeface = Typeface.create("sans-serif", Typeface.NORMAL) }
    val small = TextPaint(text).apply { textSize = 7.5f; color = GRAY }
    val bold = TextPaint(text).apply { typeface = Typeface.create("sans-serif", Typeface.BOLD) }
    val head = TextPaint(bold).apply { textSize = 11f }
    val title = TextPaint(bold).apply { textSize = 18f }
    val line = Paint().apply { color = LINE; strokeWidth = 0.6f }
    val fill = Paint().apply { color = SHADE }

    val textWidth = width - 2 * MARGIN
    private val space = height - 2 * MARGIN

    /** Blocks one after the other; begins a new page when one does not fit any more. */
    inner class Pages {
        val all = mutableListOf(mutableListOf<Block>())
        private var used = 0f

        /** [repeated] is put on top of the new page if [b] needs one. */
        fun put(b: Block, repeated: Block? = null) {
            if (used + b.height > space && all.last().isNotEmpty()) {
                all += mutableListOf<Block>()
                used = 0f
                if (repeated != null) { all.last() += repeated; used += repeated.height }
            }
            all.last() += b
            used += b.height
        }

        /** Space between two blocks; never the reason for another page. */
        fun space(height: Float) { if (used + height <= space) put(gap(height)) }
    }

    /** Every page as a drawing of [width] x [height], with [name] and its number at the bottom. */
    fun drawings(pages: Pages, name: String, number: (Int, Int) -> String): List<(Canvas) -> Unit> = pages.all.mapIndexed { i, blocks ->
        { canvas ->
            var y = MARGIN
            for (b in blocks) { b.draw(canvas, y); y += b.height }
            val footer = number(i + 1, pages.all.size)
            canvas.drawText(name, MARGIN, height - MARGIN + 14, small)
            canvas.drawText(footer, width - MARGIN - small.measureText(footer), height - MARGIN + 14, small)
        }
    }

    fun write(drawings: List<(Canvas) -> Unit>, out: OutputStream) {
        val document = PdfDocument()
        try {
            drawings.forEachIndexed { i, draw ->
                val page = document.startPage(PdfDocument.PageInfo.Builder(width, height, i + 1).create())
                draw(page.canvas)
                document.finishPage(page)
            }
            document.writeTo(out)
        } finally { document.close() }
    }

    fun gap(height: Float) = Block(height) { _, _ -> }

    /** Moves to the next page as a whole; only for a few lines. */
    fun together(parts: List<Block>) = Block(parts.sumOf { it.height.toDouble() }.toFloat()) { c, top ->
        var y = top
        for (p in parts) { p.draw(c, y); y += p.height }
    }

    fun layout(s: String, p: TextPaint, width: Float, right: Boolean = false, maxLines: Int = MAX_LINES): StaticLayout =
        StaticLayout.Builder.obtain(s, 0, s.length, p, width.toInt().coerceAtLeast(1))
            .setAlignment(if (right) Layout.Alignment.ALIGN_OPPOSITE else Layout.Alignment.ALIGN_NORMAL).setIncludePad(false)
            .setMaxLines(maxLines).setEllipsize(TextUtils.TruncateAt.END).build()

    fun words(s: String, p: TextPaint, after: Float, inset: Float = 0f): Block {
        val l = layout(s, p, textWidth - 2 * inset)
        return Block(l.height + after) { c, y -> c.put(l, MARGIN + inset, y) }
    }

    companion object {
        const val MARGIN = 36f
        /** What is not torn apart must fit on one page, also in landscape format. */
        const val MAX_LINES = 35
        val INK = Color.rgb(25, 28, 32)
        val GRAY = Color.rgb(100, 106, 114)
        val LINE = Color.rgb(205, 209, 214)
        val SHADE = Color.rgb(238, 240, 243)
    }
}

internal fun Canvas.put(l: StaticLayout, x: Float, y: Float) { save(); translate(x, y); l.draw(this); restore() }
