package com.adasmiles.drive.chips

import android.content.Context
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.drive.R
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.engine.Networks.AtWork
import com.adasmiles.engine.Networks.Trial
import com.adasmiles.drive.heat.Heat
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
class ChipReportTest {
    private val context: Context = ApplicationProvider.getApplicationContext()
    private val trials = listOf(
        Trial("users.tflite", "CPU", false, 80f, 41f, 38.25f, 0f, 0f, 0f, 0f, ""),
        Trial("users.tflite", "NPU", true, 9000f, 5f, 4.126f, 0.4f, 85.5f, 120.4f, 310f, ""),
        Trial("users.tflite", "GPU", false, 1200f, 9f, 8f, 7.5f, 0f, 0f, 0f, "gives another answer than the CPU"),
        Trial("scene.tflite", "GPU", false, 0f, 0f, 0f, 0f, 0f, 0f, 0f, "crashed"),
    )

    @Test @Config(qualifiers = "en") fun `everything we need stands in the report`() = assertEquals("""
        Phone: Maker One

        Libraries and drivers
          load libcdsprpc.so (of the phone): ok

        Known from earlier drives
          users.tflite NPU: does not answer, twice during a drive

        users.tflite (30.0 °C, 0 -> 33.5 °C, 0)
          CPU      38.25 ms, first 41.00, start 80.00, difference 0.00
          NPU      4.13 ms, first 5.00, start 9000, difference 0.40, start again 85.50, memory 120 MB, whole phone 310 MB <- in use
          GPU      not used: gives another answer than the CPU (8.00 ms, first 9.00, start 1200, difference 7.50)

        scene.tflite (33.5 °C, 0 -> 35.0 °C, 1)
          GPU      not used: crashed

        All at once, as during a drive
          users_large  NPU       6.40 ms, 21.9 /s
          35.0 °C, 1 -> 36.0 °C, 1

        Messages of the drivers
          users.tflite GPU
            E/tflite: cannot
          scene.tflite GPU
            F/libc: Fatal signal 11
    """.trimIndent(), ChipReport(context.resources).text(listOf(R.string.chips_phone to "Maker One"), record(), trials, listOf(DriveLoad.line(AtWork("users_large.tflite", "NPU", 6.4f, 21.93f)))))

    private fun record() = ChipRecord("30.0 °C, 0", listOf(
        Trial("users.tflite", "NPU", false, 0f, 0f, 0f, 0f, 0f, 0f, 0f, "does not answer, twice during a drive"),
        Trial("users.tflite", "GPU", true, 1f, 1f, 1f, 0f, 0f, 0f, 0f, ""),
    )).apply {
        drivers = listOf("load libcdsprpc.so (of the phone): ok")
        val first = listOf("I/MilesCore: net: GPU begins with /data/user/0/app/users.tflite", "E/tflite: cannot")
        note("users", "33.5 °C, 0", first)
        note("scene", "35.0 °C, 1", first + listOf("I/MilesCore: net: GPU begins with /data/user/0/app/scene.tflite", "F/libc: Fatal signal 11"))
        note(ChipLab.TOGETHER, "36.0 °C, 1", emptyList())
    }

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
            "F/libc    : Fatal signal 11", "F/DEBUG   : signal 11 (SIGSEGV), code 1", "F/DEBUG   :     x0  0000007b", "F/DEBUG   :       #00 pc 0001 libQnnHtp.so", "W/miles   : address Dorfweg 3", "E/MilesCore: trip /data/private.miles", "E/MilesCore: net: GPU refused",
            "W/LocationManager: 48.1,11.5", "E/AndroidRuntime: litert : 48.1", "--------- beginning of main",
        )
        assertEquals(
            listOf("W/litert  : [compiler_plugin.cc:41] no plugin", "E/tflite  : cannot", "E/QnnDsp  : no skel", "F/libc    : Fatal signal 11", "F/DEBUG   : signal 11 (SIGSEGV), code 1",
                "F/DEBUG   :       #00 pc 0001 libQnnHtp.so", "E/MilesCore: net: GPU refused"),
            messages(log)[""],
        )
        val many = messages(List(100) { "E/tflite: $it" }).getValue("")
        assertEquals("the first ones tell the reason, the last ones the end", listOf("E/tflite: 0", "... 80 more", "E/tflite: 99"), listOf(many.first(), many[10], many.last()))
        assertEquals(21, many.size)
    }

    private fun messages(log: List<String>) = ChipRecord("").apply { note("x", "", log) }.messages()

    @Test fun `messages belong to the network and the chip that was tried`() {
        val log = listOf(
            "E/litert: before", "I/MilesCore: net: NPU int8 begins with /data/user/0/app/users.tflite", "E/QnnDsp: no skel", "E/QnnDsp: no skel",
            "I/MilesCore: net: NPU int8 ends with /data/user/0/app/users.tflite: prepare: error 2", "I/MilesCore: net: GPU begins with scene.tflite", "E/OpenCL: no memory",
        )
        val record = ChipRecord("")
        record.note("users", "", log.take(4))
        record.note("scene", "", log)                     // the same lines stand in the log again
        assertEquals(mapOf("" to listOf("E/litert: before"), "users.tflite NPU int8" to listOf("E/QnnDsp: no skel"), "scene.tflite GPU" to listOf("E/OpenCL: no memory")), record.messages())
    }

    @Test fun `a process that dies while it asks the drivers leaves its last words`() {
        val log = listOf("I/MilesCore: net: chip: maker \"old\"", "I/MilesCore: net: loading old.so", "I/MilesCore: net: chip: maker \"QTI\"", "W/miles: private", "I/MilesCore: net: loading libQnnHtp.so")
        assertEquals(listOf("chip: maker \"QTI\"", "loading libQnnHtp.so", "the process ended here"), ChipRecord.saidBeforeTheEnd(log))
        assertEquals(listOf("the process ended here"), ChipRecord.saidBeforeTheEnd(emptyList()))
    }

    @Test fun `a chip comes back only to a phone that is really cool`() {
        assertTrue(roomForChips(Heat()))
        assertTrue(roomForChips(Heat(0, 0.7f, 36f)))
        assertTrue("no forecast", roomForChips(Heat(0, Float.NaN, 36f)))
        for (h in listOf(Heat(1, 0.5f, 30f), Heat(0, 0.85f, 30f), Heat(0, 0.5f, 41f))) assertFalse("$h", roomForChips(h))
    }
}
