package com.adasmiles.ui.design

import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.Text as MaterialText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.FirstBaseline
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.LineBreak
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import com.adasmiles.ui.R
import kotlin.math.roundToInt

val Inter = FontFamily(Font(R.font.inter_regular, FontWeight.Normal), Font(R.font.inter_semibold, FontWeight.SemiBold))
/** Drawn for large sizes: titles and numbers. */
val InterDisplay = FontFamily(Font(R.font.inter_display_semibold, FontWeight.SemiBold))

/** Digits of equal width, so a changing number does not move. It spreads hyphens and colons too, so it is not for words. */
private const val TABULAR = "tnum"
/** Height of a digit in relation to the font size. */
private const val DIGIT = 0.727f

/** Makes the box of a number end at the head and foot of its digits, so that it can be aligned exactly. */
fun Modifier.digitBox(size: TextUnit) = layout { measurable, constraints ->
    val text = measurable.measure(constraints.copy(minHeight = 0, maxHeight = Constraints.Infinity))
    val height = (size.toPx() * DIGIT).roundToInt()
    layout(text.width, height) { text.place(0, height - text[FirstBaseline]) }
}

/**
 * Text that reads in its own direction and stands where the layout begins. On a phone set to a language written from
 * right to left, "60 m" would otherwise turn into "m 60".
 */
@Composable
fun Text(
    text: String, modifier: Modifier = Modifier, style: TextStyle = LocalTextStyle.current, color: Color = Color.Unspecified, textAlign: TextAlign? = null,
    maxLines: Int = Int.MAX_VALUE, overflow: TextOverflow = TextOverflow.Clip, softWrap: Boolean = true,
) = MaterialText(
    text, modifier, color, textAlign = textAlign ?: if (LocalLayoutDirection.current == LayoutDirection.Rtl) TextAlign.Right else TextAlign.Left,
    overflow = overflow, softWrap = softWrap, maxLines = maxLines, style = style,
)

@Immutable
object Type {
    private fun text(size: TextUnit, line: TextUnit, weight: FontWeight = FontWeight.Normal) = TextStyle(
        fontFamily = Inter, fontWeight = weight, fontSize = size, lineHeight = line, textDirection = TextDirection.Content,
    )

    private fun display(size: TextUnit, line: TextUnit, tight: Double = -0.015) = TextStyle(
        fontFamily = InterDisplay, fontWeight = FontWeight.SemiBold, fontSize = size, lineHeight = line,
        letterSpacing = tight.em, textDirection = TextDirection.Content,
    )

    /** Two lines of a title get about the same length, so no single word stands alone. */
    val title = display(30.sp, 36.sp).copy(lineBreak = LineBreak.Heading)
    val heading = display(21.sp, 27.sp, -0.01)
    val strong = text(17.sp, 24.sp, FontWeight.SemiBold)
    val body = text(17.sp, 25.sp)
    val small = text(15.sp, 21.sp)
    /** Axes and legends of diagrams. */
    val tiny = text(13.sp, 17.sp)
    /** Values that carry a page. */
    val value = display(26.sp, 32.sp, -0.01)

    /** One large number. Goes with [digitBox]. */
    fun digits(size: TextUnit) = display(size, size * 1.2f, -0.045).copy(fontFeatureSettings = TABULAR)

    /** Text of the drive screen, where size follows the window instead of the font setting. */
    fun drive(size: TextUnit, strong: Boolean = true) = text(size, size * 1.2f, if (strong) FontWeight.SemiBold else FontWeight.Normal)
    /** A value on the drive screen that changes while one looks at it. */
    fun driveValue(size: TextUnit) = drive(size).copy(fontFeatureSettings = TABULAR)
}
