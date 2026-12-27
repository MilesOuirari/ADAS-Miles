package com.adasmiles.app

import android.annotation.SuppressLint
import android.content.Context
import android.opengl.EGL14
import android.opengl.GLSurfaceView
import android.os.Build
import android.util.Log
import android.view.Choreographer
import android.view.Surface
import android.view.SurfaceHolder
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.adasmiles.engine.SceneView
import com.adasmiles.engine.Source
import com.adasmiles.engine.ViewLook
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/** What a [SceneSurface] shows. Read on the GL thread for every picture. */
class SceneFeed(val source: () -> Source?, val seconds: () -> Double)

/**
 * Lowers the quality on phones that cannot draw fast enough: first without reflections, then half as many
 * pictures. Kept until the app ends, otherwise it would go up and down all the time.
 */
internal class Pace {
    @Volatile var step = 0; private set
    private var began = 0L
    private var pictures = 0
    private var slow = 0

    fun detail(wanted: Int) = if (step >= 1) 0 else wanted
    fun rate(wanted: Int) = if (step >= 2) minOf(wanted, 30) else wanted

    /** After every picture. A pause in between, for example a hidden screen, starts a new count. */
    fun picture(nanos: Long, wantedRate: Int, pause: Boolean) {
        if (pause || began == 0L) { began = nanos; pictures = 0; return }
        pictures++
        val s = (nanos - began) * 1e-9
        if (s < 3) return
        // Two bad counts in a row: a single one can come from opening another page.
        slow = if (pictures / s < 0.75 * rate(wantedRate)) slow + 1 else 0
        if (slow >= 2 && step < 2) { step++; slow = 0; Log.i("miles", "3D view: quality step $step, ${pictures / s} pictures per second") }
        began = nanos
        pictures = 0
    }

    companion object { val ofThisPhone = Pace() }
}

/** Draws the 3D view with a fixed upper picture rate, so fast displays do not heat up the phone. */
@SuppressLint("ViewConstructor")
private class SceneSurfaceView(context: Context) : GLSurfaceView(context), GLSurfaceView.Renderer, Choreographer.FrameCallback {
    @Volatile var feed: SceneFeed? = null
    @Volatile var look = ViewLook()
    @Volatile var picturesPerSecond = 60
    private val pace = Pace.ofThisPhone
    private var running = false
    private var requested = 0L

    // GL thread only
    private var scene: SceneView? = null
    private var ready = false
    private var last = 0L
    private var pixelsWide = 1
    private var pixelsHigh = 1

    init {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(8, 8, 8, 0, 24, 0)
        preserveEGLContextOnPause = true
        setRenderer(this)
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        // Called again whenever the context was lost: the old GL objects are gone already.
        val s = scene?.also { it.contextLost() } ?: SceneView(context.applicationContext.assets).also { scene = it }
        ready = s.init()
        last = 0
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        pixelsWide = width
        pixelsHigh = height
    }

    override fun onDrawFrame(gl: GL10?) {
        val s = scene ?: return
        if (!ready) return
        val now = System.nanoTime()
        val dt = if (last == 0L) 0f else ((now - last) * 1e-9f).coerceIn(0f, 0.25f)
        pace.picture(now, picturesPerSecond, pause = last == 0L || now - last > 500_000_000L)
        last = now
        val f = feed
        s.draw(f?.source?.invoke(), f?.seconds?.invoke() ?: 0.0, look.copy(detail = pace.detail(look.detail)), pixelsWide, pixelsHigh, dt)
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, w: Int, h: Int) {
        super.surfaceChanged(holder, format, w, h)
        if (Build.VERSION.SDK_INT >= 30 && holder.surface.isValid) {
            holder.surface.setFrameRate(picturesPerSecond.toFloat(), Surface.FRAME_RATE_COMPATIBILITY_DEFAULT)
        }
    }

    fun start() {
        if (running) return
        running = true
        onResume()
        Choreographer.getInstance().postFrameCallback(this)
    }

    fun stop() {
        if (!running) return
        running = false
        Choreographer.getInstance().removeFrameCallback(this)
        onPause()
    }

    override fun doFrame(nanos: Long) {
        if (!running) return
        // 10 % tolerance: display ticks are not exact.
        if (nanos - requested >= 900_000_000L / pace.rate(picturesPerSecond)) {
            requested = nanos
            requestRender()
        }
        Choreographer.getInstance().postFrameCallback(this)
    }

    /** Frees the scene on the GL thread, which ends in super.onDetachedFromWindow(). */
    override fun onDetachedFromWindow() {
        val done = CountDownLatch(1)
        queueEvent {
            scene?.let {
                // While paused no context is current; its objects disappear together with it.
                if (EGL14.eglGetCurrentContext() == EGL14.EGL_NO_CONTEXT) it.contextLost()
                it.destroy()
            }
            scene = null
            ready = false
            done.countDown()
        }
        done.await(500, TimeUnit.MILLISECONDS)
        super.onDetachedFromWindow()
    }
}

/** The 3D view as a Compose element. Stops drawing while the screen is not visible. */
@Composable
fun SceneSurface(feed: SceneFeed, look: ViewLook, picturesPerSecond: Int, modifier: Modifier = Modifier) {
    var view by remember { mutableStateOf<SceneSurfaceView?>(null) }
    val owner = LocalLifecycleOwner.current
    DisposableEffect(owner, view) {
        val v = view
        val observer = LifecycleEventObserver { _, event ->
            // STARTED, not RESUMED: in the small picture-in-picture window the activity is only started.
            if (event == Lifecycle.Event.ON_START) v?.start()
            if (event == Lifecycle.Event.ON_STOP) v?.stop()
        }
        owner.lifecycle.addObserver(observer)
        onDispose {
            owner.lifecycle.removeObserver(observer)
            v?.stop()
        }
    }
    AndroidView(
        factory = { SceneSurfaceView(it).also { v -> view = v } },
        modifier = modifier,
        update = {
            it.feed = feed
            it.look = look
            it.picturesPerSecond = picturesPerSecond
        },
    )
}
