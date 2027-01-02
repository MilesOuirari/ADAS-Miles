package com.adasmiles.drive.offroad

import com.adasmiles.drive.camera.PictureLens
import kotlinx.serialization.Serializable
import kotlinx.serialization.SerializationException
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import java.io.File
import java.io.FileOutputStream
import java.io.IOException

/** info.json: what the files of one recording mean. mobile/docs/offroad-recorder.md explains every entry. */
@Serializable
internal data class RecordingNote(
    val format: Int = 1,
    val app: String, val phone: String,
    /** How the phone sat in its holder at the start, degrees as for the display. */
    val rotation: Int,
    /** UTC, and the same moment on the clock of all files. */
    val start: String, val startMillis: Long, val t0: Double,
    /** Null while it runs: if that is still so later, the app was killed. */
    val end: String? = null,
    /** Without pauses, up to the time `t`. */
    val seconds: Double = 0.0, val t: Double = t0,
    val videos: List<VideoNote> = emptyList(),
    /** Times without any recording because the phone was hot; the last one may be open. */
    val pauses: List<PauseNote> = emptyList(),
    val lost: LostNote = LostNote(),
) {
    val pausing get() = pauses.lastOrNull()?.let { it.to == null } ?: false

    fun write(folder: File) {
        // A new file takes the place of the old one: at every moment there is a whole one.
        val new = File(folder, "$FILE.new")
        FileOutputStream(new).use { it.write(JSON.encodeToString(this).toByteArray()); it.fd.sync() }
        if (!new.renameTo(File(folder, FILE))) throw IOException("cannot write $FILE")
    }

    companion object {
        const val FILE = "info.json"
        private val JSON = Json { prettyPrint = true; encodeDefaults = true; ignoreUnknownKeys = true; allowSpecialFloatingPointValues = true }

        fun read(folder: File): RecordingNote? = try { JSON.decodeFromString<RecordingNote>(File(folder, FILE).readText()) }
        catch (e: IOException) { null } catch (e: SerializationException) { null }
    }
}

/** `rotation`: clockwise degrees that turn the rows of the camera upright. The lens belongs to the upright picture. */
@Serializable
internal data class VideoNote(
    val file: String, val width: Int, val height: Int, val rotation: Int, val lens: LensNote, val t0: Double, val pictures: Int = 0,
)

@Serializable
internal data class LensNote(val width: Int, val height: Int, val fx: Float, val fy: Float, val cx: Float, val cy: Float) {
    constructor(l: PictureLens) : this(l.width, l.height, l.fx, l.fy, l.cx, l.cy)
}

@Serializable
internal data class PauseNote(val from: Double, val to: Double? = null)

/** What did not get into the files. */
@Serializable
internal data class LostNote(
    /** The recorder was behind. */
    val picturesBusy: Long = 0,
    /** The video chip had no room, or failed. */
    val picturesChip: Long = 0,
    /** Lines of the other files. */
    val numbers: Long = 0,
)
