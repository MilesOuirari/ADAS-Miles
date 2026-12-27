package com.adasmiles.ui.trips

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.adasmiles.contracts.TripPurpose
import com.adasmiles.contracts.TripRecord
import com.adasmiles.ui.Format
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Hairline
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.Type
import com.adasmiles.ui.format

val TripPurpose.label: Int
    get() = when (this) {
        TripPurpose.OPEN -> R.string.purpose_open
        TripPurpose.PRIVATE -> R.string.purpose_private
        TripPurpose.BUSINESS -> R.string.purpose_business
        TripPurpose.COMMUTE -> R.string.purpose_commute
        TripPurpose.PRACTICE -> R.string.purpose_practice
    }

val TripPurpose.icon: ImageVector
    get() = when (this) {
        TripPurpose.OPEN -> Icons.route
        TripPurpose.PRIVATE -> Icons.home
        TripPurpose.BUSINESS -> Icons.suitcase
        TripPurpose.COMMUTE -> Icons.work
        TripPurpose.PRACTICE -> Icons.learner
    }

/** "Home to Cologne", or the time of the day if no places are known. */
@Composable
fun tripTitle(t: TripRecord): String = when {
    t.demo -> stringResource(R.string.trip_demo)
    t.startPlace.isNotBlank() && t.endPlace.isNotBlank() && t.startPlace != t.endPlace -> stringResource(R.string.trip_from_to, t.startPlace, t.endPlace)
    t.endPlace.isNotBlank() -> stringResource(R.string.trip_around, t.endPlace)
    t.startPlace.isNotBlank() -> stringResource(R.string.trip_from, t.startPlace)
    else -> stringResource(
        when (Format.at(t.startMillis, t.zoneId).hour) {
            in 4..10 -> R.string.trip_morning
            in 11..16 -> R.string.trip_day
            in 17..21 -> R.string.trip_evening
            else -> R.string.trip_night
        },
    )
}

/** One trip in a list: where and when on the left, how far and how much on the right. */
@Composable
fun TripRow(t: TripRecord, showCost: Boolean, onClick: () -> Unit, modifier: Modifier = Modifier, chosen: Boolean = false, last: Boolean = false) = Column(modifier) {
    val f = format
    val start = Format.at(t.startMillis, t.zoneId)
    val purpose = stringResource(t.purpose.label)
    Row(
        Modifier.fillMaxWidth().clickable(role = Role.Button, onClick = onClick).heightIn(min = 72.dp).padding(vertical = Space.m),
        Arrangement.spacedBy(Space.l), Alignment.CenterVertically,
    ) {
        Icon(if (t.demo) Icons.play else t.purpose.icon, null, Modifier.semantics { if (!t.demo) contentDescription = purpose }, tint = if (chosen) Miles.colors.accentInk else Miles.colors.quiet)
        Column(Modifier.weight(1f), Arrangement.spacedBy(2.dp)) {
            Text(tripTitle(t), style = if (chosen) Type.strong else Type.body, maxLines = 2, overflow = TextOverflow.Ellipsis)
            Hint(stringResource(R.string.trip_when, f.day(start), f.clock(start), f.duration(t.totals.drivingS + t.totals.standingS)))
        }
        Column(horizontalAlignment = Alignment.End, verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(f.distance(t.totals.distanceM).toString(), style = Type.strong, maxLines = 1)
            if (showCost) Text(f.money(t.totals.cost), style = Type.small, color = Miles.colors.quiet, maxLines = 1)
        }
    }
    if (!last) Hairline()
}
