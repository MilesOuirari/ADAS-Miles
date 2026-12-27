package com.adasmiles.ui

import android.content.Context
import android.content.pm.ApplicationInfo
import android.graphics.BitmapFactory
import android.os.Bundle
import android.os.Looper
import android.os.Parcel
import android.provider.Settings.Global
import android.view.View
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.unit.dp
import androidx.core.graphics.Insets
import androidx.core.view.WindowInsetsCompat
import androidx.test.core.app.ApplicationProvider
import com.adasmiles.contracts.ViewMode
import com.adasmiles.ui.sample.FakeApp
import com.adasmiles.ui.sample.FakeViews
import com.adasmiles.ui.sample.Samples
import java.util.TimeZone
import org.robolectric.Robolectric
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.android.controller.ActivityController

/** Phone, language and light in which a test looks at the app. */
data class Device(val name: String, val qualifiers: String, val fontScale: Float = 1f, val insets: Insets = Insets.of(0, 36, 0, 20)) {
    companion object {
        val Tall = Device("tall", "de-rDE-w393dp-h852dp-port-night-xhdpi")
        val Wide = Device("wide", "de-rDE-w852dp-h393dp-land-night-xhdpi", insets = Insets.of(34, 0, 0, 16))
        val DayEnglish = Device("day", "en-rGB-w393dp-h852dp-port-notnight-xhdpi")
        val DayWide = Device("daywide", "en-rGB-w852dp-h393dp-land-notnight-xhdpi", insets = Insets.of(34, 0, 0, 16))
        val Large = Device("large", "de-rDE-w393dp-h852dp-port-night-xhdpi", fontScale = 2f)
        val Small = Device("small", "de-rDE-w360dp-h640dp-port-night-xhdpi", insets = Insets.of(0, 24, 0, 0))
        val SmallWide = Device("smallwide", "de-rDE-w640dp-h360dp-land-night-xhdpi", insets = Insets.of(0, 24, 0, 0))
        val Tablet = Device("tablet", "de-rDE-w1280dp-h800dp-land-night-hdpi", insets = Insets.of(0, 24, 0, 20))
        val TabletTall = Device("tablettall", "en-rGB-w800dp-h1280dp-port-notnight-hdpi", insets = Insets.of(0, 24, 0, 20))
        val Pip = Device("pip", "de-rDE-w240dp-h135dp-land-night-xhdpi", insets = Insets.NONE)
        val Arabic = Device("rtl", "ar-ldrtl-w393dp-h852dp-port-night-xhdpi")
    }
}

/** Shows the whole app with invented parts in a chosen window. */
class TestStage(val app: FakeApp = FakeApp(views = StillViews), private val device: Device = Device.Tall, pip: Boolean = false) : AutoCloseable {
    var window by mutableStateOf(WindowInfo(pip))
    private var activity: ActivityController<ComponentActivity>

    init {
        TimeZone.setDefault(TimeZone.getTimeZone(Samples.ZONE))
        RuntimeEnvironment.setQualifiers(device.qualifiers)
        RuntimeEnvironment.setFontScale(device.fontScale)
        val phone = ApplicationProvider.getApplicationContext<Context>()
        // Without animations every picture is a finished one.
        Global.putFloat(phone.contentResolver, Global.ANIMATOR_DURATION_SCALE, 0f)
        phone.applicationInfo.flags = phone.applicationInfo.flags or ApplicationInfo.FLAG_SUPPORTS_RTL
        activity = open(null)
    }

    private fun open(state: Bundle?): ActivityController<ComponentActivity> {
        val a = Robolectric.buildActivity(ComponentActivity::class.java).create(state)
        show(a.get())
        a.start()
        if (state != null) a.restoreInstanceState(state)
        a.postCreate(state).resume().visible()
        bars(a.get())
        shadowOf(Looper.getMainLooper()).idle()
        return a
    }

    private fun show(a: ComponentActivity) = a.setContent { AdasMilesApp(app.deps, window) }

    /** Status bar, camera cut-out and gesture line of a real phone. */
    private fun bars(a: ComponentActivity) {
        val d = a.resources.displayMetrics.density
        val bars = Insets.of((device.insets.left * d).toInt(), (device.insets.top * d).toInt(), (device.insets.right * d).toInt(), (device.insets.bottom * d).toInt())
        val insets = WindowInsetsCompat.Builder().setInsets(WindowInsetsCompat.Type.systemBars(), bars).build().toWindowInsets()!!
        a.findViewById<View>(android.R.id.content).run { setOnApplyWindowInsetsListener { v, _ -> v.onApplyWindowInsets(insets) }; requestApplyInsets() }
    }

    fun back() { activity.get().onBackPressedDispatcher.onBackPressed(); shadowOf(Looper.getMainLooper()).idle() }
    val closed get() = activity.get().isFinishing
    /** For what goes to other apps and comes back. */
    val screen: ComponentActivity get() = activity.get()

    /** The phone is turned: a new activity with the old view models. */
    fun turn(qualifiers: String) {
        RuntimeEnvironment.setQualifiers(qualifiers)
        activity.recreate()
        show(activity.get())
        bars(activity.get())
        shadowOf(Looper.getMainLooper()).idle()
    }

    /** The system ends the process in the background. Only what was written to the saved state comes back. */
    fun endProcess() {
        val state = Bundle()
        activity.pause().stop().saveInstanceState(state)
        // Written down before the end, as Android does: some of it is cleared with the activity.
        val parcel = Parcel.obtain()
        parcel.writeBundle(state)
        parcel.setDataPosition(0)
        activity.destroy()
        activity = open(parcel.readBundle(ComponentActivity::class.java.classLoader))
        parcel.recycle()
    }

    override fun close() { activity.pause().stop().destroy(); shadowOf(Looper.getMainLooper()).idle() }
}

/** The live views replaced by frames of the real 3D view. */
object StillViews : FakeViews(582f / 437, { scene, look, modifier -> Still(scene, look, modifier) })

private val pictures = HashMap<String, ImageBitmap>()
private fun picture(name: String) = pictures.getOrPut(name) {
    val bytes = checkNotNull(StillViews::class.java.getResourceAsStream("/scene/$name.jpg")) { "no picture $name" }.use { it.readBytes() }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size).asImageBitmap()
}

/** What the 3D view shows; set by tests whose picture is about a certain moment. */
var moment = "drive"

@Composable
private fun Still(scene: Scene?, look: SceneLook, modifier: Modifier) = BoxWithConstraints(modifier.clipToBounds()) {
    val c = LocalConfiguration.current
    val page = maxHeight > 240.dp
    // Short phones leave less room for the road.
    val short = c.screenHeightDp < c.screenWidthDp * 1.9f
    val shape = if (c.screenWidthDp > c.screenHeightDp) "wide" else "tall"
    val name = when {
        scene == null -> "camera"
        // Low and wide where it is a part of a page instead of its ground.
        scene is Scene.Parked -> "parked_${if (look.night) "night" else "day"}_${if (page) shape else "box"}"
        scene is Scene.Recorded -> "replay_${if (look.night) "night" else "day"}_${if (shape == "tall" && short) "small" else shape}"
        moment == "drive" && look.angle == ViewMode.TOP -> "top_night_tall"
        moment == "drive" && look.night && shape == "tall" && short -> "drive_night_small"
        else -> "${moment}_${if (look.night) "night" else "day"}_$shape"
    }
    Image(picture(name), null, Modifier.matchParentSize(), contentScale = if (scene == null) ContentScale.FillBounds else ContentScale.Crop)
}
