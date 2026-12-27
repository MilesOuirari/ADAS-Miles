package com.adasmiles.ui.accident

import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.AlertDialog
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.core.net.toUri
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.adasmiles.contracts.AccidentReport
import com.adasmiles.ui.AppPermission
import com.adasmiles.ui.Grant
import com.adasmiles.ui.R
import com.adasmiles.ui.UiDeps
import com.adasmiles.ui.design.Button
import com.adasmiles.ui.design.ButtonKind
import com.adasmiles.ui.design.Confirm
import com.adasmiles.ui.design.Gap
import com.adasmiles.ui.design.Hint
import com.adasmiles.ui.design.Icons
import com.adasmiles.ui.design.Miles
import com.adasmiles.ui.design.Note
import com.adasmiles.ui.design.NoteKind
import com.adasmiles.ui.design.Point
import com.adasmiles.ui.design.Section
import com.adasmiles.ui.design.Shapes
import com.adasmiles.ui.design.Space
import com.adasmiles.ui.design.Text
import com.adasmiles.ui.design.TextButton

/** The camera app may write to this one address. Newer versions of Android do not grant that by themselves. */
internal object TakePhoto : ActivityResultContracts.TakePicture() {
    override fun createIntent(context: Context, input: Uri): Intent = super.createIntent(context, input).apply {
        clipData = ClipData.newRawUri(null, input)
        addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION or Intent.FLAG_GRANT_READ_URI_PERMISSION)
    }
}

/**
 * The answer of the camera app arrives under a fixed name. The usual launcher keeps its name at the place of the page,
 * and that changes when the phone is turned for the photo.
 */
@Composable
internal fun rememberTakePhoto(model: AccidentViewModel): () -> Unit {
    val registry = checkNotNull(LocalActivityResultRegistryOwner.current).activityResultRegistry
    var camera by remember { mutableStateOf<ActivityResultLauncher<Uri>?>(null) }
    DisposableEffect(registry, model) {
        val launcher = registry.register("accident-photo-${model.id}", TakePhoto, model::photoTaken)
        camera = launcher
        onDispose { camera = null; launcher.unregister() }
    }
    return { model.takePhoto { camera?.launch(it.toUri()) } }
}

@Composable
internal fun Photos(deps: UiDeps, model: AccidentViewModel, report: AccidentReport, trouble: AccidentViewModel.Trouble?, takePhoto: () -> Unit) {
    val grants by deps.system.grants.collectAsStateWithLifecycle()
    var shown by rememberSaveable { mutableStateOf<String?>(null) }
    var deleting by rememberSaveable { mutableStateOf(false) }
    Text(stringResource(R.string.accident_photos_why))
    Gap(Space.l)
    Button(stringResource(R.string.accident_photo_take), takePhoto, Modifier.fillMaxWidth(), if (report.photos.isEmpty()) ButtonKind.MAIN else ButtonKind.PLAIN, Icons.camera, minHeight = 72.dp)
    if (grants[AppPermission.CAMERA] != Grant.GRANTED) Hint(stringResource(R.string.accident_camera_ask), Modifier.padding(top = Space.s))
    when (trouble) {
        AccidentViewModel.Trouble.NoCamera -> { Gap(Space.m); Note(stringResource(R.string.accident_camera_none), kind = NoteKind.CAUTION, icon = Icons.camera) }
        AccidentViewModel.Trouble.NoPhoto -> { Gap(Space.m); Note(stringResource(R.string.accident_photo_failed), kind = NoteKind.CAUTION, icon = Icons.camera) }
        else -> Unit
    }
    report.photos.chunked(COLUMNS).forEachIndexed { row, names ->
        Gap(if (row == 0) Space.l else Space.s)
        Row(horizontalArrangement = Arrangement.spacedBy(Space.s)) {
            names.forEachIndexed { i, name ->
                val label = stringResource(R.string.accident_photo, row * COLUMNS + i + 1)
                Box(
                    Modifier.weight(1f).aspectRatio(1f).clip(Shapes.control).background(Miles.colors.panel).clickable(role = Role.Button) { shown = name }.semantics { contentDescription = label },
                ) { photo(deps, model.photoPath(name), 200.dp)?.let { Image(it, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop) } }
            }
            repeat(COLUMNS - names.size) { Spacer(Modifier.weight(1f)) }
        }
    }
    Section(stringResource(R.string.accident_photo_ideas))
    Point(Icons.view, R.string.accident_photo_overview)
    Point(Icons.car, R.string.accident_photo_cars)
    Point(Icons.plate, R.string.accident_photo_plates)
    Point(Icons.search, R.string.accident_photo_damage)
    Point(Icons.road, R.string.accident_photo_marks)
    Point(Icons.sign, R.string.accident_photo_signs)
    Hint(stringResource(R.string.accident_photo_people), Modifier.padding(top = Space.s))

    val name = shown?.takeIf { it in report.photos } ?: return
    if (deleting) Confirm(
        stringResource(R.string.accident_photo_delete_ask), stringResource(R.string.accident_photo_delete_text), stringResource(R.string.delete),
        { model.deletePhoto(name); deleting = false; shown = null }, { deleting = false },
    ) else AlertDialog(
        { shown = null }, title = { Text(stringResource(R.string.accident_photo, report.photos.indexOf(name) + 1)) }, shape = Shapes.panel,
        text = { photo(deps, model.photoPath(name), 480.dp)?.let { Image(it, null, Modifier.widthIn(max = 280.dp).heightIn(max = 360.dp).fillMaxWidth()) } },
        confirmButton = { TextButton(stringResource(R.string.ok), { shown = null }) },
        dismissButton = { TextButton(stringResource(R.string.accident_photo_delete), { deleting = true }, color = Miles.colors.alarmInk) },
    )
}

private const val COLUMNS = 3

@Composable
private fun photo(deps: UiDeps, path: String, side: Dp): ImageBitmap? {
    val pixels = with(LocalDensity.current) { side.roundToPx() }
    return produceState<ImageBitmap?>(null, path, pixels) { value = deps.views.picture(path, pixels) }.value
}
