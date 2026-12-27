package com.adasmiles.ui

import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.isRoot
import androidx.compose.ui.test.junit4.ComposeTestRule
import androidx.compose.ui.text.TextLayoutResult

/** Faults that can be found without eyes: too small to touch, no name for a screen reader, text that is cut off. */
object LayoutRules {
    fun check(rule: ComposeTestRule, touchDp: Float, smallestTextSp: Float): List<String> {
        val faults = mutableListOf<String>()
        for (root in rule.onAllNodes(isRoot(), useUnmergedTree = true).fetchSemanticsNodes()) walk(root) { n ->
            val density = n.layoutInfo.density
            val c = n.config
            val action = c.getOrNull(SemanticsActions.OnClick) ?: c.getOrNull(SemanticsActions.SetProgress)
            // Pages laid out outside of the scrolled part have no size on the screen.
            val seen = n.boundsInRoot.width > 1 && n.boundsInRoot.height > 1
            if (action != null && seen && c.getOrNull(SemanticsProperties.IsDialog) == null) {
                val w = n.size.width / density.density
                val h = n.size.height / density.density
                if (w < touchDp - 0.6f || h < touchDp - 0.6f) faults += "small to touch: ${name(n)} ${w.toInt()} x ${h.toInt()} dp"
                if (name(n).isBlank()) faults += "no name: ${c.getOrNull(SemanticsProperties.Role) ?: Role.Button} at ${n.boundsInRoot}"
            }
            val layouts = mutableListOf<TextLayoutResult>()
            c.getOrNull(SemanticsActions.GetTextLayoutResult)?.action?.invoke(layouts)
            for (l in layouts) {
                val text = l.layoutInput.text.text
                // A field of one line moves its text along with the cursor.
                if (text.isBlank() || c.contains(SemanticsProperties.EditableText)) continue
                // The box of a single large number is lower than its line on purpose.
                val lines = 0 until l.lineCount
                if (l.multiParagraph.didExceedMaxLines || lines.any { l.isLineEllipsized(it) || l.getLineRight(it) - l.getLineLeft(it) > n.size.width * 1.03f + 1 } || (l.lineCount > 1 && l.getLineBottom(l.lineCount - 1) > n.size.height + 2))
                    faults += "cut off: \"$text\" in ${n.size.width} x ${n.size.height}, needs ${l.getLineRight(0) - l.getLineLeft(0)}"
                val size = l.layoutInput.style.fontSize.value * density.fontScale
                if (size < smallestTextSp) faults += "small text: \"$text\" $size dp"
                // A word broken in the middle is as bad as one cut off.
                for (i in 0 until l.lineCount - 1) {
                    val end = l.getLineEnd(i)
                    if (end in 1 until text.length && text[end - 1].isLetter() && text[end].isLetter()) faults += "word broken: \"$text\""
                }
            }
        }
        return faults.distinct()
    }

    private fun walk(n: SemanticsNode, visit: (SemanticsNode) -> Unit) { visit(n); n.children.forEach { walk(it, visit) } }

    private fun name(n: SemanticsNode): String {
        val parts = mutableListOf<String>()
        walk(n) { x ->
            x.config.getOrNull(SemanticsProperties.ContentDescription)?.let { parts += it }
            x.config.getOrNull(SemanticsProperties.Text)?.let { t -> parts += t.map { it.text } }
            x.config.getOrNull(SemanticsProperties.EditableText)?.let { parts += it.text.ifEmpty { "field" } }
        }
        return parts.joinToString(" ").trim()
    }
}
