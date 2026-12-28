package com.adasmiles.drive.chips

import android.content.Context
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.drive.R
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.engine.Networks.AtWork
import com.adasmiles.engine.Networks.Trial
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
class ChipReportTest {
    private val context: Context = ApplicationProvider.getApplicationContext()
    private val trials = listOf(
        Trial("users.tflite", "CPU", false, 80f, 41f, 38.25f, 0f, ""),
        Trial("users.tflite", "NPU", true, 900f, 5f, 4.126f, 0.4f, ""),
        Trial("users.tflite", "GPU", false, 1200f, 9f, 8f, 7.5f, "gives another answer than the CPU"),
        Trial("scene.tflite", "GPU", false, 0f, 0f, 0f, 0f, "stopped the app"),
    )

    @Test @Config(qualifiers = "en") fun `everything we need stands in the report`() = assertEquals("""
        Phone: Maker One

        users.tflite
          CPU      38.25 ms, first 41.00, start 80.00, difference 0.00
          NPU      4.13 ms, first 5.00, start 900, difference 0.40 <- in use
          GPU      not used: gives another answer than the CPU (8.00 ms, first 9.00, start 1200, difference 7.50)

        scene.tflite
          GPU      not used: stopped the app

        All at once, as during a drive
          users_large  NPU       6.40 ms, 21.9 /s

        Messages of the drivers
          E/QnnDsp: no skel
    """.trimIndent(), ChipReport(context.resources).text(listOf(R.string.chips_phone to "Maker One"), trials, listOf(DriveLoad.line(AtWork("users_large.tflite", "NPU", 6.4f, 21.93f))), listOf("E/QnnDsp: no skel")))

    @Test fun `the best networks of the app work together`() {
        fun names(vararg n: String) = DriveLoad.of(ModelPaths(emptyList(), "", n.map { "/m/$it.tflite" })) { 7f }.map { it.path.substringAfterLast('/') to it.onCpu }
        assertEquals(listOf("users_large.tflite" to false, "facing.tflite" to false, "scene.tflite" to false, "road.tflite" to true), names("road", "scene", "users", "users_large", "yolox_nano", "facing"))
        assertEquals(listOf("users.tflite" to false), names("signs", "yolox_nano", "users"))
        assertEquals(emptyList<Any>(), names())
        val all = listOf("facing", "road", "scene", "signs", "users", "users_large").map { "/m/$it.tflite" }
        assertEquals(listOf(5, 0, 4, 2, 1, 3).map(all::get), DriveLoad.mostNeededFirst(all))
    }

    @Test fun `only lines about the chips are taken from the log`() {
        val log = listOf(
            "W/litert  : [compiler_plugin.cc:41] no plugin", "I/litert  : chatter", "E/tflite  : cannot", "D/QnnDsp  : chatter", "E/QnnDsp  : no skel", "E/QnnDsp  : no skel",
            "F/libc    : Fatal signal 11", "W/miles   : address Dorfweg 3", "E/MilesCore: trip /data/private.miles", "E/MilesCore: net: GPU refused",
            "W/LocationManager: 48.1,11.5", "E/AndroidRuntime: litert : 48.1", "--------- beginning of main",
        )
        assertEquals(
            listOf("W/litert  : [compiler_plugin.cc:41] no plugin", "E/tflite  : cannot", "E/QnnDsp  : no skel", "F/libc    : Fatal signal 11", "E/MilesCore: net: GPU refused"),
            ChipReport.useful(log),
        )
        assertEquals("the last ones count", 40, ChipReport.useful(List(100) { "E/tflite: $it" }).size)
        assertEquals("E/tflite: 99", ChipReport.useful(List(100) { "E/tflite: $it" }).last())
    }
}
