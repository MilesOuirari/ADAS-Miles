package com.adasmiles.drive.route

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import com.adasmiles.contracts.Navigation
import com.adasmiles.drive.R

/** Turn-by-turn navigation in Google Maps, or any other map app if it is not installed. */
internal class MapNavigation(private val context: Context) : Navigation {
    override fun navigateTo(destination: String): Boolean {
        val place = destination.trim()
        if (place.isEmpty()) return false
        val q = Uri.encode(place)
        // Documented by Google: https://developers.google.com/maps/documentation/urls/android-intents
        if (open(Intent(Intent.ACTION_VIEW, Uri.parse("google.navigation:q=$q&mode=d")).setPackage(GOOGLE_MAPS))) return true
        val any = Intent(Intent.ACTION_VIEW, Uri.parse("geo:0,0?q=$q"))
        // The chooser itself always opens, even when it has nothing to offer.
        if (context.packageManager.queryIntentActivities(any, 0).isEmpty()) return false
        return open(Intent.createChooser(any, context.getString(R.string.route_chooser)))
    }

    private fun open(intent: Intent): Boolean = try {
        context.startActivity(intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
        true
    } catch (_: ActivityNotFoundException) { false } catch (_: SecurityException) { false }

    private companion object { const val GOOGLE_MAPS = "com.google.android.apps.maps" }
}
