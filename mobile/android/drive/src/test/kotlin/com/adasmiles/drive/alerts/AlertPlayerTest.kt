package com.adasmiles.drive.alerts

import android.content.Context
import android.media.AudioDeviceInfo
import android.media.AudioManager
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.adasmiles.contracts.AlertLevel
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** Only the rules. Whether a sound is really heard, only a phone in a car can tell. */
@RunWith(AndroidJUnit4::class)
class AlertPlayerTest {
    private val phone = listOf(AudioDeviceInfo.TYPE_BUILTIN_EARPIECE, AudioDeviceInfo.TYPE_BUILTIN_SPEAKER, AudioDeviceInfo.TYPE_TELEPHONY)
    private val said = listOf(AlertLevel.INFO, AlertLevel.CAUTION, AlertLevel.CRITICAL)

    @Test fun `a car that is connected but plays the radio does not swallow a warning`() {
        for (other in listOf(
            AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, AudioDeviceInfo.TYPE_BLE_HEADSET, AudioDeviceInfo.TYPE_BLE_SPEAKER, AudioDeviceInfo.TYPE_WIRED_HEADPHONES, AudioDeviceInfo.TYPE_WIRED_HEADSET,
            AudioDeviceInfo.TYPE_LINE_ANALOG, AudioDeviceInfo.TYPE_AUX_LINE, AudioDeviceInfo.TYPE_USB_DEVICE, AudioDeviceInfo.TYPE_USB_HEADSET,
        )) assertEquals("output $other", said, said.filter { fromPhoneToo(it, phone + other, muted = false) })
        assertEquals("the phone plays it anyway", emptyList<AlertLevel>(), said.filter { fromPhoneToo(it, phone, muted = false) })
    }

    @Test fun `an emergency is heard although the phone is turned down, the rest is not`() =
        assertEquals(listOf(AlertLevel.CRITICAL), said.filter { fromPhoneToo(it, phone, muted = true) })

    @Test fun `the lowest step of the volume is as good as silence`() {
        val context = ApplicationProvider.getApplicationContext<Context>()
        val audio = context.getSystemService(AudioManager::class.java)
        fun muted(step: Int): Boolean { audio.setStreamVolume(AudioManager.STREAM_MUSIC, step, 0); return PhoneSpeaker(context).muted() }
        assertTrue(muted(0))
        assertTrue(muted(1))
        assertFalse(muted(audio.getStreamMaxVolume(AudioManager.STREAM_MUSIC) / 2))
    }
}
