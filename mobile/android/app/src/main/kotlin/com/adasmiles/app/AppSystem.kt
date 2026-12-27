package com.adasmiles.app

import android.content.ActivityNotFoundException
import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.SystemClock
import android.provider.Settings
import android.util.Log
import android.view.WindowManager
import androidx.core.app.ActivityCompat
import androidx.core.content.FileProvider
import androidx.core.content.edit
import androidx.core.net.toUri
import com.adasmiles.drive.Permission
import com.adasmiles.drive.Permissions
import com.adasmiles.drive.car.CarDevice
import com.adasmiles.drive.route.SmallWindow
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.PairedDevice
import com.adasmiles.ui.SystemPage
import com.adasmiles.ui.SystemSlots
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException

/** What only the activity can do. Lives as long as the app and knows the activity that is there at the moment. */
class AppSystem(private val context: Context, private val permissions: Permissions, private val devices: () -> List<CarDevice>) : SystemSlots {
    private var activity: MainActivity? = null
    private val refused = context.getSharedPreferences("permissions", Context.MODE_PRIVATE)
    private val grantsFlow = MutableStateFlow(read())
    override val grants: StateFlow<Map<AppPermission, Grant>> get() = grantsFlow
    private var asked: AppPermission? = null
    private var askedAt = 0L

    fun attach(a: MainActivity) { activity = a; refresh() }
    fun detach(a: MainActivity) { if (activity === a) activity = null }

    // Permissions

    fun refresh() { grantsFlow.value = read() }

    /**
     * Android does not say whether it would still show its question. It does until the second refusal, and after
     * the first one it recommends an explanation. So: refused before and no recommendation any more = blocked.
     */
    private fun read(): Map<AppPermission, Grant> = AppPermission.entries.associateWith { p ->
        when {
            permissions.granted(p.own) -> { if (refused.contains(p.name)) refused.edit { remove(p.name) }; Grant.GRANTED }
            explains(p) -> { if (!refused.contains(p.name)) refused.edit { putBoolean(p.name, true) }; Grant.ASKABLE }
            refused.contains(p.name) && activity != null -> Grant.BLOCKED
            else -> Grant.ASKABLE
        }
    }

    private fun explains(p: AppPermission): Boolean {
        val a = activity ?: return false
        return permissions.toAsk(p.own).any { ActivityCompat.shouldShowRequestPermissionRationale(a, it) }
    }

    override fun request(permission: AppPermission) {
        val names = permissions.toAsk(permission.own)
        if (names.isEmpty()) { refresh(); return }
        asked = permission
        askedAt = SystemClock.elapsedRealtime()
        activity?.question?.launch(names)
    }

    /** The question was answered, or Android did not show it at all. */
    fun answered() {
        val p = asked
        asked = null
        // Nobody reads and refuses this fast: the system answered by itself, so only its settings help.
        if (p != null && !permissions.granted(p.own) && !explains(p) && SystemClock.elapsedRealtime() - askedAt < BY_ITSELF_MS)
            refused.edit { putBoolean(p.name, true) }
        refresh()
    }

    // Pages and other apps

    override fun open(page: SystemPage) {
        val own = "package:${context.packageName}".toUri()
        val app = Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, own)
        val wanted = when (page) {
            SystemPage.APP -> app
            SystemPage.LOCATION -> Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS)
            SystemPage.BLUETOOTH -> Intent(Settings.ACTION_BLUETOOTH_SETTINGS)
            SystemPage.NOTIFICATIONS -> Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, context.packageName)
            SystemPage.SUBSCRIPTIONS -> Intent(Intent.ACTION_VIEW, "https://play.google.com/store/account/subscriptions?package=${context.packageName}".toUri())
        }
        if (!go(wanted) && page != SystemPage.SUBSCRIPTIONS) go(app)
    }

    private fun go(intent: Intent): Boolean = try {
        (activity ?: context).startActivity(if (activity == null) intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK) else intent)
        true
    } catch (e: ActivityNotFoundException) { Log.w("miles", "no app for $intent", e); false } catch (e: SecurityException) { Log.w("miles", "not allowed: $intent", e); false }

    override fun dial(number: String) = go(Intent(Intent.ACTION_DIAL, Uri.fromParts("tel", number.replace(" ", ""), null)))

    override fun share(address: String, mime: String) = share(address.toUri(), mime)

    private fun share(address: Uri, mime: String) {
        val send = Intent(Intent.ACTION_SEND).setType(mime).putExtra(Intent.EXTRA_STREAM, address)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        // The permission to read follows the clip data through the share sheet.
        send.clipData = ClipData.newRawUri(null, address)
        go(Intent.createChooser(send, null).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
    }

    override fun shareText(fileName: String, mime: String, text: String) {
        try {
            // The folder that the provider of :drive hands out; it is emptied after a day.
            val file = File(File(context.cacheDir, "shared").apply { mkdirs() }, fileName.replace(UNSAFE, "_"))
            file.writeText(text)
            share(FileProvider.getUriForFile(context, "${context.packageName}.files", file), mime)
        } catch (e: IOException) { Log.e("miles", "cannot share $mime", e) }
    }

    // Window

    override fun enterPictureInPicture() = activity?.let { SmallWindow.enter(it) } ?: false

    override fun setBrightness(value: Float?) {
        val w = activity?.window ?: return
        w.attributes = w.attributes.apply { screenBrightness = value?.coerceIn(0.01f, 1f) ?: WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE }
    }

    override fun keepScreenOn(on: Boolean) {
        val w = activity?.window ?: return
        if (on) w.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) else w.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
    }

    override suspend fun pairedDevices(): List<PairedDevice> = withContext(Dispatchers.IO) { devices().map { PairedDevice(it.name, it.address, it.phone) } }

    private val AppPermission.own get() = when (this) {
        AppPermission.CAMERA -> Permission.CAMERA
        AppPermission.LOCATION -> Permission.LOCATION
        AppPermission.NOTIFICATIONS -> Permission.NOTIFICATIONS
        AppPermission.BLUETOOTH -> Permission.BLUETOOTH
    }

    private companion object {
        const val BY_ITSELF_MS = 250L
        val UNSAFE = Regex("""[\\/:*?"<>|\p{Cntrl}]""")
    }
}
