package com.adasmiles.drive.chips

import android.app.ActivityManager
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.opengl.EGL14
import android.opengl.GLES20
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.PowerManager
import android.os.RemoteException
import android.util.Log
import com.adasmiles.drive.R
import com.adasmiles.engine.Networks
import kotlinx.coroutines.suspendCancellableCoroutine
import java.io.IOException
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.coroutines.resume

/** The real phone: another process for the trials, and everything the report says about the phone. */
internal class PhoneBench(private val context: Context, private val models: () -> List<String>) : ChipBench {
    override fun networks() = DriveLoad.mostNeededFirst(models())
    override fun needsTrial(path: String) = Networks.needsTrial(path)
    override fun forget(path: String) = Networks.forget(path)

    override suspend fun work(paths: List<String>, seconds: Float, all: Boolean, onDone: () -> Unit): Boolean {
        val order = Bundle().apply {
            putStringArrayList(ChipTrialService.PATHS, ArrayList(paths))
            putFloat(ChipTrialService.SECONDS, seconds)
            putBoolean(ChipTrialService.ALL, all)
        }
        return paths.isEmpty() || ask(order, paths.size) { onDone() }
    }

    override suspend fun together(paths: List<String>, seconds: Float): List<String> {
        var lines = emptyList<String>()
        val order = Bundle().apply {
            putStringArrayList(ChipTrialService.PATHS, ArrayList(paths))
            putFloat(ChipTrialService.SECONDS, seconds)
            putBoolean(ChipTrialService.TOGETHER, true)
        }
        ask(order, 1) { lines = it.data.getStringArrayList(ChipTrialService.LINES).orEmpty() }
        return lines
    }

    /** Gives the other process something to do and waits for so many answers. False if it died before. */
    private suspend fun ask(what: Bundle, answers: Int, onAnswer: (Message) -> Unit): Boolean =
        suspendCancellableCoroutine { waiting ->
            val over = AtomicBoolean()
            var left = answers
            lateinit var connection: ServiceConnection
            fun end(result: Boolean) {
                if (!over.compareAndSet(false, true)) return
                context.unbindService(connection)
                if (waiting.isActive) waiting.resume(result)
            }
            val inbox = Messenger(Handler(Looper.getMainLooper()) { m ->
                if (m.what == ChipTrialService.DONE && !over.get()) { onAnswer(m); if (--left == 0) end(true) }
                true
            })
            connection = object : ServiceConnection {
                override fun onServiceConnected(name: ComponentName?, service: IBinder?) {
                    if (service == null) { end(false); return }
                    val order = Message.obtain(null, ChipTrialService.START)
                    order.replyTo = inbox
                    order.data = what
                    try { Messenger(service).send(order) } catch (_: RemoteException) { end(false) }
                }
                override fun onServiceDisconnected(name: ComponentName?) = end(false)
                override fun onBindingDied(name: ComponentName?) = end(false)
            }
            waiting.invokeOnCancellation { if (over.compareAndSet(false, true)) context.unbindService(connection) }
            if (!context.bindService(Intent(context, ChipTrialService::class.java), connection, Context.BIND_AUTO_CREATE)) end(false)
        }

    override fun report(paths: List<String>, together: List<String>): String =
        ChipReport(context.resources).text(phone(), paths.flatMap(Networks::results), together, messages())

    private fun phone(): List<Pair<Int, String>> {
        val app = context.packageManager.getPackageInfo(context.packageName, 0)
        val memory = ActivityManager.MemoryInfo().also { context.getSystemService(ActivityManager::class.java).getMemoryInfo(it) }
        val power = context.getSystemService(PowerManager::class.java)
        val chip = if (Build.VERSION.SDK_INT >= 31) "${Build.SOC_MANUFACTURER} ${Build.SOC_MODEL}, ${Build.HARDWARE}" else "${Build.HARDWARE}, ${Build.BOARD}"
        val heat = if (Build.VERSION.SDK_INT >= 29) power.currentThermalStatus.toString() else "?"
        return listOf(
            R.string.chips_app to "${app.versionName}, LiteRT $LITERT, QNN $QNN",
            R.string.chips_phone to "${Build.MANUFACTURER} ${Build.MODEL}",
            R.string.chips_android to "${Build.VERSION.RELEASE} (${Build.VERSION.SDK_INT}), ${Build.DISPLAY}",
            R.string.chips_chip to "$chip, ${Runtime.getRuntime().availableProcessors()} CPU, ${memory.totalMem shr 20} MB",
            R.string.chips_gpu to gpu(),
            R.string.chips_heat to "$heat${if (power.isPowerSaveMode) ", " + context.getString(R.string.chips_saver) else ""}",
        )
    }

    /** Maker, name and driver version as OpenGL tells them. */
    private fun gpu(): String {
        val display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        val version = IntArray(2)
        if (!EGL14.eglInitialize(display, version, 0, version, 1)) return "?"
        val configs = arrayOfNulls<android.opengl.EGLConfig>(1)
        val count = IntArray(1)
        val wanted = intArrayOf(EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT, EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT, EGL14.EGL_NONE)
        if (!EGL14.eglChooseConfig(display, wanted, 0, configs, 0, 1, count, 0) || count[0] < 1) return "?"
        val gl = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE), 0)
        val surface = EGL14.eglCreatePbufferSurface(display, configs[0], intArrayOf(EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE), 0)
        // The display belongs to the whole app: only the own context and surface are given back.
        return try {
            if (!EGL14.eglMakeCurrent(display, surface, surface, gl)) "?"
            else listOf(GLES20.GL_VENDOR, GLES20.GL_RENDERER, GLES20.GL_VERSION).joinToString { GLES20.glGetString(it).orEmpty() }
        } finally {
            EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
            EGL14.eglDestroySurface(display, surface)
            EGL14.eglDestroyContext(display, gl)
        }
    }

    /** Why a chip was refused stands only in the log. An app sees nothing but its own lines there. */
    private fun messages(): List<String> = try {
        val p = ProcessBuilder("logcat", "-d", "-v", "tag", "-t", "3000", "-b", "main,crash").redirectErrorStream(true).start()
        val lines = p.inputStream.bufferedReader().use { it.readLines() }
        p.waitFor(2, TimeUnit.SECONDS)
        ChipReport.useful(lines)
    } catch (e: IOException) { Log.w("miles", "no log", e); emptyList() }

    private companion object {
        /** As in gradle/libs.versions.toml. */
        const val LITERT = "2.5.0"
        const val QNN = "2.53.0"
    }
}
