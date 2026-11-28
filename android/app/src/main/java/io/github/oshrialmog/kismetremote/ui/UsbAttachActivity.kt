package io.github.oshrialmog.kismetremote.ui

import android.app.Activity
import android.os.Bundle
import io.github.oshrialmog.kismetremote.service.CaptureService
import io.github.oshrialmog.kismetremote.source.CaptureState

/**
 * Started by Android when a board or dongle is plugged in (the manifest's device filter). With
 * "always open" ticked in Android's dialog, the app has the device from then on, also after a
 * board's reboot. A running capture is told to look for it; nothing is shown.
 */
class UsbAttachActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (CaptureState.running.value) CaptureService.rescan(this)
        finish()
    }
}
