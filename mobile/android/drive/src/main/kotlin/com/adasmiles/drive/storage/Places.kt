package com.adasmiles.drive.storage

import android.content.Context
import android.location.Address
import android.location.Geocoder
import android.os.Build
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runInterruptible
import kotlinx.coroutines.withTimeoutOrNull
import java.io.IOException
import java.util.Locale

/** Address of a position; null if it cannot be found out now. */
internal fun interface Places { suspend fun name(lat: Double, lon: Double): String? }

/** The phone's own address service, which asks its maker's server. Used only after a trip or an accident, and only if the driver wants it. */
internal class SystemPlaces(private val context: Context) : Places {
    override suspend fun name(lat: Double, lon: Double): String? {
        if (!Geocoder.isPresent()) return null
        val geocoder = Geocoder(context, Locale.getDefault())
        return withTimeoutOrNull(TIMEOUT_MS) {
            try {
                if (Build.VERSION.SDK_INT >= 33) {
                    val answer = CompletableDeferred<Address?>()
                    geocoder.getFromLocation(lat, lon, 1, object : Geocoder.GeocodeListener {
                        override fun onGeocode(found: MutableList<Address>) { answer.complete(found.firstOrNull()) }
                        override fun onError(message: String?) { answer.complete(null) }
                    })
                    answer.await()
                } else runInterruptible(Dispatchers.IO) {
                    @Suppress("DEPRECATION") geocoder.getFromLocation(lat, lon, 1)?.firstOrNull()
                }
            } catch (_: IOException) { null } catch (_: IllegalArgumentException) { null }
        }?.let(::format)
    }

    companion object {
        private const val TIMEOUT_MS = 8_000L

        /** "Hauptstr. 5, 80331 München"; as much of it as is known. */
        fun format(a: Address): String? {
            val street = listOfNotNull(a.thoroughfare, a.subThoroughfare.takeIf { a.thoroughfare != null }).joinToString(" ")
            val town = listOfNotNull(a.postalCode, a.locality ?: a.subAdminArea).joinToString(" ")
            return listOf(street, town).filter { it.isNotBlank() }.joinToString(", ").ifBlank { a.getAddressLine(0) }
        }
    }
}
