package io.github.oshrialmog.kismetremote

import android.app.Application
import io.github.oshrialmog.kismetremote.service.CaptureService

class KismetRemoteApp : Application() {
    override fun onCreate() {
        super.onCreate()
        Settings.init(this)
        CaptureService.createChannel(this)
    }
}
