package com.adasmiles.drive.alerts

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioTrack
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.os.VibrationAttributes
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.util.Log
import com.adasmiles.contracts.Alert
import com.adasmiles.contracts.AlertLevel
import com.adasmiles.contracts.Settings

/** Plays cues. An interface, so tests can listen. */
internal interface Speaker {
    /** Loads the sounds; before that everything is silent. */
    fun open()
    fun play(cue: Cue)
    fun inCall(): Boolean
    fun close()
}

/** Connects the engine's alerts with sound and vibration. May be called from any thread, any number of times. */
internal class Alerts(private val speaker: Speaker) {
    private val policy = AlertPolicy()

    @Synchronized fun offer(alert: Alert, settings: Settings, seconds: Double) {
        policy.next(alert, settings, seconds, speaker::inCall)?.let(speaker::play)
    }

    @Synchronized fun hint(settings: Settings, seconds: Double) { policy.hint(settings, seconds, speaker::inCall)?.let(speaker::play) }

    @Synchronized fun open() { policy.reset(); speaker.open() }
    @Synchronized fun close() = speaker.close()
}

/**
 * Ready loaded sounds in the audio system, so that starting one is a single call. They follow the
 * volume for media and navigation, not the ringer, which many drivers have switched off.
 */
internal class PhoneSpeaker(private val context: Context) : Speaker {
    private val audio = context.getSystemService(AudioManager::class.java)
    private val vibrator: Vibrator = if (Build.VERSION.SDK_INT >= 31) context.getSystemService(VibratorManager::class.java).defaultVibrator
    else @Suppress("DEPRECATION") context.getSystemService(Vibrator::class.java)
    private val attributes = AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE)
        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build()
    private val focus = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK)
        .setAudioAttributes(attributes).setWillPauseWhenDucked(false).build()
    private var tracks: Map<Tone, AudioTrack> = emptyMap()
    /** The urgent sounds once more, tied to the phone's own speaker. */
    private var direct: Map<Tone, AudioTrack> = emptyMap()
    private var thread: HandlerThread? = null
    private var handler: Handler? = null
    private val release = Runnable { audio.abandonAudioFocusRequest(focus) }

    override fun open() {
        if (thread != null) return
        thread = HandlerThread("miles-sound", Process.THREAD_PRIORITY_AUDIO).also { it.start(); handler = Handler(it.looper) }
        tracks = Tone.entries.mapNotNull { t -> load(t)?.let { t to it } }.toMap()
        val own = audio.getDevices(AudioManager.GET_DEVICES_OUTPUTS).firstOrNull { it.type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER }
        direct = if (own == null) emptyMap() else listOf(Tone.BRAKE, Tone.PERSON).mapNotNull { t ->
            load(t)?.let { it.preferredDevice = own; t to it }
        }.toMap()
    }

    private fun load(tone: Tone): AudioTrack? = try {
        val samples = ToneMaker.samples(tone)
        val track = AudioTrack.Builder().setAudioAttributes(attributes)
            .setAudioFormat(AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setSampleRate(ToneMaker.RATE).setChannelMask(AudioFormat.CHANNEL_OUT_MONO).build())
            .setTransferMode(AudioTrack.MODE_STATIC).setBufferSizeInBytes(samples.size * 2)
            .setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY).build()
        track.write(samples, 0, samples.size)
        track
    } catch (e: RuntimeException) {
        // Too many sounds are open in the system. The others and the vibration still work.
        Log.e("miles", "sound $tone: $e")
        null
    }

    override fun play(cue: Cue) {
        cue.tone?.let { tone ->
            (tracks.values + direct.values).forEach { if (it.playState == AudioTrack.PLAYSTATE_PLAYING) it.pause() }
            start(tracks[tone], cue.volume)
            // Bluetooth adds up to a quarter of a second: too much for an emergency.
            if (cue.level == AlertLevel.CRITICAL && overBluetooth()) start(direct[tone], cue.volume)
            // Asking takes a moment; the sound must not wait for it.
            handler?.apply {
                removeCallbacks(release)
                post { audio.requestAudioFocus(focus) }
                postDelayed(release, ToneMaker.millis(tone) + 150L)
            }
        }
        cue.buzz?.let(::vibrate)
    }

    private fun start(track: AudioTrack?, volume: Float) {
        if (track == null) return
        try {
            track.stop()
            track.reloadStaticData()
            track.setVolume(volume)
            track.play()
        } catch (e: IllegalStateException) { Log.e("miles", "sound: $e") }
    }

    private fun overBluetooth() = audio.getDevices(AudioManager.GET_DEVICES_OUTPUTS).any {
        it.type == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP || it.type == AudioDeviceInfo.TYPE_BLE_HEADSET || it.type == AudioDeviceInfo.TYPE_BLE_SPEAKER
    }

    private fun vibrate(pattern: LongArray) {
        if (!vibrator.hasVibrator()) return
        val effect = VibrationEffect.createWaveform(pattern, -1)
        if (Build.VERSION.SDK_INT >= 33) vibrator.vibrate(effect, VibrationAttributes.createForUsage(VibrationAttributes.USAGE_ALARM))
        else @Suppress("DEPRECATION") vibrator.vibrate(effect, AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ALARM).build())
    }

    override fun inCall() = audio.mode == AudioManager.MODE_IN_CALL || audio.mode == AudioManager.MODE_IN_COMMUNICATION

    override fun close() {
        handler?.post(release)
        thread?.quitSafely()
        thread = null
        handler = null
        (tracks.values + direct.values).forEach { it.release() }
        tracks = emptyMap()
        direct = emptyMap()
    }
}
