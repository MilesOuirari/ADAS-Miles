package com.adasmiles.ui.drive

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.style.TextOverflow
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.Field
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Page
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Shapes
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type

/** Hands a destination to the map app. Typing is only offered while the car stands; known places need one touch. */
@Composable
fun DestinationPanel(places: List<String>, typing: Boolean, noMapApp: Boolean, onGo: (String) -> Unit, onBack: () -> Unit, busy: Boolean = false) {
    var text by rememberSaveable { mutableStateOf("") }
    Page(stringResource(R.string.destination_title), onBack) {
        Hint(stringResource(R.string.destination_about))
        if (noMapApp) {
            Gap(Space.l)
            Note(stringResource(R.string.destination_no_app), kind = NoteKind.CAUTION)
        }
        if (typing) {
            Gap(Space.l)
            Field(
                text, { text = it }, stringResource(R.string.destination_field),
                options = KeyboardOptions(capitalization = KeyboardCapitalization.Words, imeAction = ImeAction.Go),
            )
            Gap(Space.m)
            Button(
                stringResource(if (busy) R.string.destination_opening else R.string.destination_go), { onGo(text) }, Modifier.fillMaxWidth(), icon = Icons.pin,
                enabled = text.isNotBlank() && !busy, minHeight = Space.driveTouch,
            )
        } else {
            Gap(Space.l)
            Note(stringResource(R.string.destination_moving))
        }
        if (places.isNotEmpty()) {
            Section(stringResource(R.string.destination_known))
            for (place in places) {
                Gap(Space.s)
                Row(
                    Modifier.fillMaxWidth().heightIn(min = Space.driveTouch).clip(Shapes.control).background(Miles.colors.panel).border(Space.hair, Miles.colors.line, Shapes.control)
                        .clickable(enabled = !busy, role = Role.Button) { onGo(place) }.padding(horizontal = Space.l, vertical = Space.m),
                    Arrangement.spacedBy(Space.l), Alignment.CenterVertically,
                ) {
                    Icon(Icons.pin, null, tint = Miles.colors.accentInk)
                    Text(place, style = Type.heading, maxLines = 2, overflow = TextOverflow.Ellipsis)
                }
            }
        }
    }
}
