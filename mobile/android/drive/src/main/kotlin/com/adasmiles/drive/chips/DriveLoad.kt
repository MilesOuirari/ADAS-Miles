package com.adasmiles.drive.chips

import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.engine.Networks
import java.io.File
import java.util.Locale

/** What the networks have to do together during a drive with 15 pictures per second. */
internal object DriveLoad {
    fun of(models: ModelPaths, measured: (String) -> Float? = Networks::measured): List<Networks.Load> = listOfNotNull(
        // The whole picture, and the middle of every second one again.
        models.sized("users", measured)?.let { Networks.Load(it, 22f) },
        // Eight road users per picture.
        models.find("facing")?.let { Networks.Load(it, 120f) },
        models.sized("scene", measured)?.let { Networks.Load(it, 5f) },
        models.find("road")?.let { Networks.Load(it, 5f, onCpu = true) },
    )

    /** What a drive needs most comes first, because the first drive may start before all chips are tried. */
    fun mostNeededFirst(networks: List<String>) = networks.sortedBy { path ->
        NEEDED.indexOf(File(path).name.removeSuffix(".tflite")).takeIf { it >= 0 } ?: NEEDED.size
    }

    private val NEEDED = listOf("users_large", "facing", "scene_large", "users", "scene")

    /** For the report. */
    fun line(n: Networks.AtWork) = "%-12s %-9s %.2f ms, %.1f /s".format(Locale.ROOT, n.net.removeSuffix(".tflite"), n.way, n.ms, n.perSecond)
}
