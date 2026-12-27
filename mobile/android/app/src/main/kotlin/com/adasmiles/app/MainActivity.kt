package com.adasmiles.app

import android.content.Intent
import android.media.AudioManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.lifecycleScope
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.drive.route.SmallWindow
import com.adasmiles.ui.AdasMilesApp
import com.adasmiles.ui.WindowInfo
import com.adasmiles.ui.mayDrive
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

/** The only screen. Everything that has to survive it lives in [MilesApplication]. */
class MainActivity : ComponentActivity() {
    private val app get() = application as MilesApplication
    private var small by mutableStateOf(false)
    /** The driver tapped "start the drive" on the notification of his car. */
    private var startWanted = false
    private val driving get() = app.services.controller.state.value.phase.let { it == DrivePhase.STARTING || it == DrivePhase.DRIVING }

    /** The question of the system for permissions; the answer is read again in [AppSystem.answered]. */
    val question = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { app.system.answered() }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        app.system.attach(this)
        // The volume keys turn what the warnings use, also while nothing sounds.
        volumeControlStream = AudioManager.STREAM_MUSIC
        small = isInPictureInPictureMode
        addOnPictureInPictureModeChangedListener { small = it.isInPictureInPictureMode }
        startWanted = app.services.startedByCar(intent)
        lifecycleScope.launch {
            // With this Android 12 and later shrink the app by themselves when the map app opens.
            app.services.controller.state.map { it.phase == DrivePhase.STARTING || it.phase == DrivePhase.DRIVING }
                .distinctUntilChanged().collect { SmallWindow.prepare(this@MainActivity, it) }
        }
        setContent { AdasMilesApp(app.deps, WindowInfo(small)) }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        if (app.services.startedByCar(intent)) startWanted = true
    }

    override fun onResume() {
        super.onResume()
        app.system.refresh()
        // Only now does Android let the drive use camera and position.
        if (startWanted) {
            startWanted = false
            if (mayDrive(app.services.settings.settings.value)) app.services.controller.start()
        }
    }

    /** Android 8 to 11 do not shrink the app by themselves. */
    override fun onUserLeaveHint() {
        super.onUserLeaveHint()
        if (Build.VERSION.SDK_INT < 31 && driving) SmallWindow.enter(this)
    }

    override fun onDestroy() {
        app.system.detach(this)
        super.onDestroy()
    }
}
