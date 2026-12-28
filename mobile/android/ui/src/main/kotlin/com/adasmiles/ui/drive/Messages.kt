package com.adasmiles.ui.drive

import androidx.annotation.StringRes
import androidx.compose.ui.graphics.vector.ImageVector
import com.adasmiles.contracts.AlertKind
import com.adasmiles.contracts.Problem
import com.adasmiles.contracts.Sight
import com.adasmiles.contracts.SightReason
import com.adasmiles.ui.R
import com.adasmiles.ui.design.Icons

/** Words of a message: few enough to be read in one glance. */
class Words(@param:StringRes val title: Int, @param:StringRes val detail: Int? = null, val icon: ImageVector)

val Message.words: Words
    get() = when (this) {
        is Message.Critical -> when (kind) {
            AlertKind.PERSON_AHEAD -> Words(R.string.critical_person, icon = Icons.person)
            AlertKind.CLOSING_IN, AlertKind.TOO_CLOSE -> Words(R.string.critical_brake, icon = Icons.closingIn)
            else -> Words(R.string.critical_other, icon = Icons.warning)
        }
        is Message.Caution -> alert(kind)
        is Message.Info -> alert(kind)
        is Message.Rest -> Words(R.string.rest, R.string.rest_detail, Icons.clock)
        is Message.Waiting -> Words(R.string.waiting, R.string.waiting_detail, Icons.pause)
        is Message.Trouble -> trouble(problem)
        is Message.PoorSight -> Words(
            if (sight == Sight.BLIND) R.string.sight_blind else R.string.sight_reduced,
            when (reason) {
                SightReason.NONE -> R.string.sight_careful
                SightReason.DARK -> R.string.sight_dark
                SightReason.GLARE -> R.string.sight_glare
                SightReason.LOW_CONTRAST -> R.string.sight_fog
                SightReason.COVERED -> R.string.sight_covered
                SightReason.SHAKING -> R.string.sight_shaking
            }, Icons.eyeLimited,
        )
        is Message.Learning -> Words(R.string.learning, R.string.learning_detail, Icons.camera)
    }

private fun alert(kind: AlertKind) = when (kind) {
    AlertKind.CLOSING_IN -> Words(R.string.alert_closing_in, icon = Icons.closingIn)
    AlertKind.TOO_CLOSE -> Words(R.string.alert_too_close, icon = Icons.tooClose)
    AlertKind.PERSON_AHEAD -> Words(R.string.alert_person, icon = Icons.person)
    AlertKind.SPEEDING -> Words(R.string.alert_speeding, icon = Icons.warning)
    AlertKind.LANE_DRIFT -> Words(R.string.alert_lane, icon = Icons.lane)
    AlertKind.LEAD_MOVED -> Words(R.string.alert_moved, icon = Icons.moved)
    AlertKind.LIMITED_VIEW -> Words(R.string.sight_reduced, icon = Icons.eyeLimited)
    AlertKind.NONE -> Words(R.string.critical_other, icon = Icons.warning)
}

private fun trouble(p: Problem) = when (p) {
    Problem.NO_CAMERA_PERMISSION, Problem.CAMERA_FAILED, Problem.CAMERA_BUSY, Problem.MODEL_FAILED -> Words(R.string.trouble_camera, R.string.trouble_no_warnings, Icons.camera)
    Problem.TOO_HOT -> Words(R.string.trouble_hot, R.string.trouble_no_warnings, Icons.heat)
    Problem.NO_LOCATION_PERMISSION, Problem.LOCATION_OFF -> Words(R.string.trouble_location, R.string.trouble_no_speed, Icons.satellite)
    Problem.NO_GYROSCOPE -> Words(R.string.trouble_gyroscope, R.string.trouble_less_exact, Icons.phone)
    Problem.STORAGE_FULL -> Words(R.string.trouble_storage, R.string.trouble_not_recorded, Icons.storage)
    Problem.NETWORKS_MISSING -> Words(R.string.trouble_storage, R.string.trouble_no_lights, Icons.storage)
    Problem.SOUND_OFF -> Words(R.string.trouble_sound, R.string.trouble_sound_text, Icons.speakerLow)
    Problem.NOTIFICATIONS_OFF -> Words(R.string.trouble_notifications, null, Icons.bell)
}
