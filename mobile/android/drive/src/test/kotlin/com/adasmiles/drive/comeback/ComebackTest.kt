package com.adasmiles.drive.comeback

import android.Manifest
import android.app.Application
import android.app.Notification
import android.app.NotificationManager
import android.content.ComponentName
import android.content.Intent
import android.content.IntentFilter
import android.os.Binder
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.SystemClock
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.DrivePhase
import com.adasmiles.contracts.Reading
import com.adasmiles.contracts.Settings
import com.adasmiles.drive.DriveControl
import com.adasmiles.drive.DriveParts
import com.adasmiles.drive.DriveService
import com.adasmiles.drive.DriveStores
import com.adasmiles.drive.FakeCamera
import com.adasmiles.drive.FakeEngine
import com.adasmiles.drive.FakeSpeaker
import com.adasmiles.drive.Notifications
import com.adasmiles.drive.PhoneMemory
import com.adasmiles.drive.R
import com.adasmiles.drive.Steps
import com.adasmiles.drive.camera.CameraPicture
import com.adasmiles.drive.incident.Incidents
import com.adasmiles.drive.models.ModelPaths
import com.adasmiles.drive.offroad.FakeRecorder
import com.adasmiles.drive.storage.CarStore
import com.adasmiles.drive.storage.MilesDatabase
import com.adasmiles.drive.storage.TripFiles
import com.adasmiles.drive.storage.TripStore
import com.adasmiles.drive.storage.preferences
import com.adasmiles.drive.storage.toRecord
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.Shadows.shadowOf
import java.io.File
import java.time.Duration

/** The process of a drive dies in the middle of it. */
@RunWith(AndroidJUnit4::class)
class ComebackTest {
    private val app = ApplicationProvider.getApplicationContext<Application>()
    private val db = MilesDatabase.open(app, null)
    private val files = TripFiles(File(app.noBackupFilesDir, "trips"), "miles")
    private val markFile = File(app.noBackupFilesDir, "drive.mark")
    private val steps = Steps()
    /** What the watch beside the drive was told. */
    private val told = mutableListOf<Message>()

    /** Everything that lives and dies with the process. */
    private inner class AppProcess {
        val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
        val careful = mutableListOf<Boolean>()
        val engines = mutableListOf<FakeEngine>()
        var visible = true
        val trips = TripStore(app, db, files, { _, _ -> null }, { _, _, _ -> true }, steps.millis)
        val comeback = Comeback(app, scope, DriveMark(markFile) { steps.nanos() / 1_000_000 })
        val control = DriveControl(
            DriveParts(
                app, recorder = { FakeRecorder() }, engine = { FakeEngine(steps).also { engines += it } }, camera = { _, turn, onFrame -> FakeCamera(turn, onFrame) }, speaker = { FakeSpeaker() },
                encoder = { _, _ -> error("no video chip") }, models = { ModelPaths(listOf("small", "large"), "signs") }, measured = { null },
                careful = { careful += it }, nanos = steps.nanos, millis = steps.millis, pause = steps.pause,
            ),
            DriveStores(trips, files, Incidents(app, db.incidents(), TripFiles(File(app.noBackupFilesDir, "incidents"), "mp4")),
                PhoneMemory(preferences(app, "phone${System.nanoTime()}", scope)), MutableStateFlow(settings), Notifications(app)),
            CarStore(db.cars(), db.trips(), scope, "My car"), scope, CameraPicture(), { visible }, comeback = comeback,
        )
        fun phase() = control.state.value.phase
        fun service() = Robolectric.buildService(DriveService::class.java).get()
        fun drive(seconds: Int) {
            engines.last().now = Reading(0.0, speed = 20f, gpsOk = true, latitude = 48.1, longitude = 11.5, fps = 15f, latencyMs = 60f)
            steps.run(seconds * 20)
        }
        fun die() = scope.cancel()
    }

    @Before fun build() {
        shadowOf(app).grantPermissions(Manifest.permission.CAMERA, Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.POST_NOTIFICATIONS)
        val watch = Messenger(Handler(Looper.getMainLooper()) { told += Message.obtain(it); true })
        shadowOf(app).setComponentNameAndServiceForBindService(ComponentName(app, DriveWatch::class.java), watch.binder)
        DriveWatch.leaving = { left++ }
        DriveWatch.life = null
        val main = ComponentName(app, "com.adasmiles.app.MainActivity")
        shadowOf(app.packageManager).addActivityIfNotPresent(main)
        shadowOf(app.packageManager).addIntentFilterForActivity(main, IntentFilter(Intent.ACTION_MAIN).apply { addCategory(Intent.CATEGORY_LAUNCHER) })
    }

    @After fun close() { db.close(); DriveWatch.leaving = {} }

    private var settings = Settings()
    private var left = 0
    private fun offered() = shadowOf(app.getSystemService(NotificationManager::class.java)).getNotification(Notifications.OFFER_ID)
        ?.extras?.getCharSequence(Notification.EXTRA_TITLE)?.toString()

    /** A drive of a new process, begun on the screen. */
    private fun begun(): AppProcess = AppProcess().apply {
        control.start()
        control.serviceReady(service())
        steps.until("driving") { phase() == DrivePhase.DRIVING }
    }

    private fun broughtBack(): AppProcess = AppProcess().apply {
        visible = false
        assertTrue(control.wasCutOff())
        control.comeBack(service())
        steps.until("driving again") { phase() == DrivePhase.DRIVING }
    }

    @Test fun `a drive goes on after a crash, with both parts of the trip`() {
        begun().apply {
            // The trip is stored every five seconds on another thread, which may lag behind on a busy computer.
            repeat(8) { n ->
                drive(5)
                steps.until("stored") { runBlocking { db.trips().unfinished().single().toRecord().totals.distanceM } > 100 * n + 80 }
            }
            die()
        }
        val next = broughtBack()
        // At the same time the start of the app tidies up. The trip that has just begun is not one of those that were cut off.
        next.drive(1)
        runBlocking { next.trips.tidy(90, true) }
        next.drive(40)
        assertEquals("the networks stay on the processor", listOf(true), next.careful)
        steps.until("the driver is told") { offered() == app.getString(R.string.drive_back) }
        next.control.stop()
        steps.until("idle") { next.phase() == DrivePhase.IDLE }
        assertEquals("only for this drive", listOf(true, false), next.careful)
        val trips = runBlocking { next.trips.trips.first() }
        assertEquals(2, trips.size)
        assertTrue("$trips", trips.all { it.totals.distanceM in 600.0..850.0 && it.file != null })
        assertFalse("it has ended as it should", next.control.wasCutOff())
        next.die()
    }

    @Test fun `off the road the way is there again, and the driver still on his way back`() {
        // Nobody may keep where he was: all the more it must not vanish in the middle of the drive.
        settings = Settings(offRoad = true, savePlaces = false)
        val way = File(files.folder.parentFile, "way/way.bin")
        for (byHand in listOf(false, true)) {
            begun().apply {
                steps.until("off-road") { engines.last().offRoad.on }
                drive(1)
                control.offRoad!!.goBack(true)
                steps.until("going back") { steps.run(2); control.state.value.offRoad?.way?.goingBack == true }
                drive(6)
                engines.last().offRoad.stop(keepWay = true)         // as the core leaves it
                way.setLastModified(System.currentTimeMillis() - 20 * 60_000)
                die()
            }
            val next = if (byHand) begun() else broughtBack()
            next.apply {
                steps.until("off-road again") { engines.last().offRoad.on }
                assertEquals(true, engines.last().offRoad.sameDrive)
                assertTrue(way.readText(), way.readText().startsWith("way back way"))
                drive(1)
                assertTrue(control.state.value.offRoad!!.way.goingBack)
                control.stop()
                steps.until("idle") { phase() == DrivePhase.IDLE }
                assertFalse(way.exists())
                die()
            }
        }
        settings = Settings(offRoad = true)
        begun().apply { steps.until("off-road") { engines.last().offRoad.on }; assertEquals("another drive", false, engines.last().offRoad.sameDrive); control.stop(); steps.until("idle") { phase() == DrivePhase.IDLE }; die() }
    }

    @Test fun `nothing comes back by itself without a reason`() {
        assertFalse("no drive", AppProcess().control.wasCutOff())
        begun().apply {
            drive(6)
            control.stop()
            steps.until("idle") { phase() == DrivePhase.IDLE }
            die()
        }
        assertFalse("ended by the driver", AppProcess().control.wasCutOff())
        begun().apply { drive(6); die() }
        steps.seconds += 100
        assertTrue(AppProcess().control.wasCutOff())
        steps.seconds += 100
        assertFalse("too long ago", AppProcess().control.wasCutOff())
        steps.seconds = 10.0
        assertFalse("the phone was switched off meanwhile", AppProcess().control.wasCutOff())
        markFile.writeText("nonsense")
        assertFalse(AppProcess().control.wasCutOff())
    }

    @Test fun `it does not come back again and again`() {
        begun().apply { drive(6); die() }
        repeat(3) { broughtBack().apply { drive(6); die() } }
        assertFalse(AppProcess().control.wasCutOff())

        begun().apply { drive(6); die() }
        repeat(5) { broughtBack().apply { drive(6); steps.seconds += 700; drive(6); die() } }
        assertTrue("many hours, few crashes", AppProcess().control.wasCutOff())
    }

    @Test fun `the watch knows whether the drive has ended`() {
        val drive = begun()
        steps.until("watched") { told.isNotEmpty() }
        assertEquals(DriveWatch.WATCH, told.single().what)
        assertTrue(told.single().data.getBinder(DriveWatch.LIFE)!!.isBinderAlive)
        drive.control.stop()
        steps.until("idle") { drive.phase() == DrivePhase.IDLE }
        assertEquals(listOf(DriveWatch.WATCH, DriveWatch.OVER), told.map { it.what })
        assertEquals(1, shadowOf(app).unboundServiceConnections.size)
        drive.die()
    }

    // The process beside the drive

    /** Another process, seen from here. */
    private class Life : Binder() {
        private var heir: IBinder.DeathRecipient? = null
        override fun linkToDeath(recipient: IBinder.DeathRecipient, flags: Int) { heir = recipient }
        fun die() = heir!!.binderDied()
    }

    private fun pass(ms: Long) = shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms))
    private val mark = DriveMark(app)

    private fun watching(life: Life): DriveWatch = Robolectric.buildService(DriveWatch::class.java).create().get().also { tell(it, life) }
    private fun tell(watch: DriveWatch, life: Life, marked: Boolean = true) {
        Messenger(watch.onBind(Intent())).send(Message.obtain(null, DriveWatch.WATCH).apply { data = Bundle().apply {
            putBinder(DriveWatch.LIFE, life)
            putBoolean(DriveWatch.MARKED, marked)
        } })
        pass(0)
    }

    @Test fun `a drive that does not come back is reported with one tap to go on`() {
        SystemClock.setCurrentTimeMillis(100_000)
        mark.begin(0)
        val life = Life()
        val watch = watching(life)
        pass(1000)
        life.die()
        watch.onUnbind(Intent())
        pass(DriveWatch.WAIT_MS - 100)
        assertNull("it still has a chance", offered())
        pass(200)
        assertEquals(app.getString(R.string.drive_broken), offered())
        assertEquals("the process is not needed any more", 1, left)
        val tap = shadowOf(app.getSystemService(NotificationManager::class.java)).getNotification(Notifications.OFFER_ID).contentIntent
        assertTrue(Notifications.takeStart(shadowOf(tap).savedIntent))
    }

    @Test fun `on a full phone the driver hears of it all the same`() {
        File(markFile.path + ".new").mkdirs()             // the mark cannot be written
        val drive = begun()
        steps.until("watched") { told.isNotEmpty() }
        assertFalse(told.single().data.getBoolean(DriveWatch.MARKED))
        assertNull(mark.left())
        drive.die()

        val watch = Robolectric.buildService(DriveWatch::class.java).create().get()
        val ended = Life()
        tell(watch, ended, marked = false)
        Messenger(watch.onBind(Intent())).send(Message.obtain(null, DriveWatch.OVER))
        pass(0)
        ended.die()
        pass(60_000)
        assertNull("this one told that it was over", offered())

        val cutOff = Life()
        tell(watch, cutOff, marked = false)
        cutOff.die()
        pass(60_000)
        assertEquals(app.getString(R.string.drive_broken), offered())
    }

    @Test fun `a drive that comes back or has ended is no news`() {
        SystemClock.setCurrentTimeMillis(100_000)
        mark.begin(0)
        val first = Life()
        watching(first).onUnbind(Intent())
        pass(1000)
        first.die()
        pass(1500)
        mark.begin(1)
        val watch = watching(Life())                       // Android makes a new object, in the same process
        pass(60_000)
        assertNull(offered())
        assertEquals("the watch is needed again", 0, left)

        val second = Life()
        tell(watch, second)
        mark.end()
        second.die()
        pass(60_000)
        assertNull(offered())

        // As it should be: told first, then unbound.
        Messenger(watch.onBind(Intent())).send(Message.obtain(null, DriveWatch.OVER))
        pass(0)
        val before = left
        watch.onUnbind(Intent())
        assertEquals(before + 1, left)
    }
}
