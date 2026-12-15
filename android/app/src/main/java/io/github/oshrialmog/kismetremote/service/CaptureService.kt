package io.github.oshrialmog.kismetremote.service

import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ServiceInfo
import android.hardware.usb.UsbManager
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.PowerManager
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import io.github.oshrialmog.kismetremote.AppLog
import io.github.oshrialmog.kismetremote.R
import io.github.oshrialmog.kismetremote.Settings
import io.github.oshrialmog.kismetremote.flash.Chip
import io.github.oshrialmog.kismetremote.flash.Flasher
import io.github.oshrialmog.kismetremote.gps.PhoneGps
import io.github.oshrialmog.kismetremote.kismet.SourceRunner
import io.github.oshrialmog.kismetremote.source.CaptureState
import io.github.oshrialmog.kismetremote.source.EspSource
import io.github.oshrialmog.kismetremote.source.RtlSource
import io.github.oshrialmog.kismetremote.source.SourceStatus
import io.github.oshrialmog.kismetremote.ui.MainActivity
import io.github.oshrialmog.kismetremote.usb.DeviceKind
import io.github.oshrialmog.kismetremote.usb.UsbDevices
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors

/**
 * Runs the capture while the screen is off: one Kismet source per board and dongle that is set to
 * capture, each with its own connection to Kismet, as the Python helper runs one per --source.
 * A device plugged in later is started when it appears; one that goes away is waited for by its
 * source, which Kismet sees as an error until it is back.
 */
class CaptureService : Service() {

    /** A running source; stop(why) ends it, telling Kismet why, and lets its device go. */
    private class Running(val runner: SourceRunner, val stop: (String) -> Unit)

    private val running = ConcurrentHashMap<String, Running>()
    /** Held while a source is added to [running], and while the capture's stop takes them all */
    private val lifecycle = Any()
    private val worker = Executors.newSingleThreadExecutor()
    private val handler = Handler(Looper.getMainLooper())
    private var wakeLock: PowerManager.WakeLock? = null
    private var wifiLock: WifiManager.WifiLock? = null
    @Volatile private var active = false
    /** A stop is letting the devices go (on its own thread) */
    @Volatile private var stopping = false

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.action) {
                UsbManager.ACTION_USB_DEVICE_ATTACHED -> scanSoon()
                UsbManager.ACTION_USB_DEVICE_DETACHED -> AppLog.i("a USB device was unplugged")
            }
        }
    }

    private val tick = object : Runnable {
        override fun run() {
            if (!active) return
            notifyStatus()
            handler.postDelayed(this, 5000)
        }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_STOP -> {
                // A second Stop (the app's, the notification's) while the first goes on: that one
                // ends the service when it is done, and this one must not end it under it
                if (stopping) return START_NOT_STICKY
                if (!active) {
                    ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
                    stopSelf()
                    return START_NOT_STICKY
                }
                stopping = true
                CaptureState.setStopping(true)
                // Every source closes its connection and lets its device go, which takes seconds:
                // not on the main thread, which would freeze the screen meanwhile
                Thread({
                    try {
                        stopCapture()
                    } finally {
                        stopping = false
                        CaptureState.setStopping(false)
                        handler.post {
                            if (!active) {  // not if a new capture started meanwhile
                                ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
                                stopSelf()
                            }
                        }
                    }
                }, "capture-stop").start()
                return START_NOT_STICKY
            }
            ACTION_RESCAN -> if (active) scanSoon()
            ACTION_RESTART -> if (active) restartSoon(intent.getStringExtra(EXTRA_KIND), intent.getStringExtra(EXTRA_ID))
            // A start while a stop goes on waits for the user to start again: the devices are
            // still being let go
            else -> if (!stopping) startCapture()
        }
        return START_STICKY
    }

    private fun foregroundTypes(): Int {
        if (Build.VERSION.SDK_INT < 29) return 0
        var types = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        if (Settings.app.value.useGps && PhoneGps.hasPermission(this)) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION
        return types
    }

    @SuppressLint("WakelockTimeout")
    private fun startCapture() {
        ServiceCompat.startForeground(this, NOTIFICATION_ID, notification("starting"), foregroundTypes())
        if (active) {
            scanSoon()
            return
        }
        val s = Settings.app.value
        if (!s.configured) {
            AppLog.w("set the Kismet server and login in Settings first")
            ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
            stopSelf()
            return
        }
        active = true
        CaptureState.setRunning(true)
        AppLog.i("capture started: Kismet at ${s.endpoint().display} as ${s.nodeName}")
        val pm = getSystemService(Context.POWER_SERVICE) as PowerManager
        wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "KismetRemote:capture").apply { acquire() }
        val wm = applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager
        @Suppress("DEPRECATION")
        wifiLock = wm.createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "KismetRemote:capture").apply { acquire() }
        if (s.useGps) {
            PhoneGps.gpsName = "${s.nodeName}-gps"
            PhoneGps.start(this)
        }
        val filter = IntentFilter().apply {
            addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
            addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
        }
        ContextCompat.registerReceiver(this, usbReceiver, filter, ContextCompat.RECEIVER_EXPORTED)
        handler.post(tick)
        scanSoon()
    }

    /**
     * Runs a task on the worker, where nothing a source's stop throws, or an interrupt, may end
     * the process: it is logged, and the worker goes on with its next task.
     */
    private fun onWorker(what: String, task: () -> Unit) {
        worker.execute {
            try {
                task()
            } catch (e: InterruptedException) {
                AppLog.w("$what: interrupted")
            } catch (e: Throwable) {
                AppLog.e("$what: ${e.message}", e)
            }
        }
    }

    /** Starts a source for each device that should capture and has none yet. */
    private fun scanSoon() {
        onWorker("looking for devices") {
            if (!active) return@onWorker
            for (d in UsbDevices.list(this)) {
                if (!active) return@onWorker
                val device = d.device ?: continue
                // The app learns a board's MAC and a dongle's serial only once it has the device
                if (!d.hasPermission && !UsbDevices.requestPermission(this, device)) {
                    AppLog.w("no permission for ${device.deviceName}; it is left out")
                    continue
                }
                val found = UsbDevices.list(this).firstOrNull { it.device?.deviceName == device.deviceName } ?: continue
                try {
                    startSource(found.kind, found.id)
                } catch (e: Exception) {
                    notStarted(found.kind, found.id, e)
                }
            }
            notifyStatus()
        }
    }

    private fun enabled(kind: DeviceKind, id: String) = when (kind) {
        DeviceKind.ESP -> Settings.espConfig(id).enabled
        DeviceKind.RTL -> Settings.rtlConfig(id).enabled
    }

    private fun statusId(kind: DeviceKind, id: String) = (if (kind == DeviceKind.ESP) "esp:" else "rtl:") + id

    /** A device whose source could not start (a channel list that does not parse, say): its card says why. */
    private fun notStarted(kind: DeviceKind, id: String, e: Exception) {
        AppLog.e("$id: ${e.message}", e)
        CaptureState.put(SourceStatus(statusId(kind, id), id, kismet = "${SourceStatus.NOT_STARTED}: ${e.message ?: e.javaClass.simpleName}"))
    }

    /**
     * Applies one device's settings as they are now, while the capture runs: its source stops, if
     * it runs, and starts again if the device is on. After a change of frequency or radio, its
     * connection ends and a new one opens the device afresh, under the uuid of its new settings;
     * after its switch is turned off, Kismet is told so, and the device is let go. The other
     * sources go on undisturbed. One device at a time, in the order asked (the worker's queue).
     */
    private fun restartSoon(kindName: String?, id: String?) {
        val kind = DeviceKind.entries.firstOrNull { it.name == kindName } ?: return
        if (id == null) return
        onWorker("applying the settings of $id") {
            if (!active) return@onWorker
            val on = enabled(kind, id)
            val old = synchronized(lifecycle) { running.remove("${kind.name}:$id") }
            old?.stop?.invoke(if (on) "restarting with new settings from the phone" else "turned off on the phone")
            if (!on) {
                CaptureState.remove(statusId(kind, id))  // and any "not started" it had
                if (old != null) AppLog.i("$id: turned off")
            } else {
                AppLog.i("$id: ${if (old != null) "restarting" else "starting"} with its settings")
                try {
                    startSource(kind, id)
                } catch (e: Exception) {
                    notStarted(kind, id, e)
                }
            }
            notifyStatus()
        }
    }

    /**
     * Starts a device's source, unless it runs already, is off, or the capture is stopping: under
     * [lifecycle], so that a stop that takes the sources away cannot miss one started meanwhile.
     */
    private fun startSource(kind: DeviceKind, id: String): Unit = synchronized(lifecycle) {
        if (!active) return
        if (id.startsWith("usb:")) return  // no serial number: nothing to know it by
        val key = "${kind.name}:$id"
        if (running.containsKey(key)) return
        if (!enabled(kind, id)) return
        val sid = statusId(kind, id)
        if (sid in CaptureState.held.value) {
            // A source of an earlier capture (or of a change of settings) is still letting the device
            // go: started when it has (stopSource), not now, when both would take it
            if (CaptureState.defer(sid)) AppLog.i("$id: waiting for its previous source to let it go")
            CaptureState.put(SourceStatus(sid, id, kismet = "${SourceStatus.WAITING} its previous source to let it go"))
            return
        }
        val s = Settings.app.value
        when (kind) {
            DeviceKind.ESP -> {
                val cfg = Settings.espConfig(id)
                if (!cfg.enabled) return
                val flash = Flasher.state.value
                if (flash.running && flash.board == id) {
                    // Its reset brings it back on USB, which brings this here: the flasher has it.
                    // The flasher asks for a scan when it is done, which starts it then.
                    AppLog.i("$id: being flashed; started when the flasher is done")
                    CaptureState.put(SourceStatus(statusId(kind, id), id, kismet = "waiting for the flasher"))
                    return
                }
                // A board the flasher found to be an ESP32-S3 is never asked for the NGV detector
                val src = EspSource(this, id, cfg, s.nodeName, s.useGps, knownS3 = flash.board == id && flash.chip == Chip.ESP32S3)
                val runner = SourceRunner(src.name, { Settings.app.value.endpoint() }, src) { st ->
                    CaptureState.edit(src.id, src) { it.copy(kismet = st) }
                }
                running[key] = Running(runner) { why -> stopSource(runner, src.id, why) { src.shutdown() } }
                CaptureState.hold(src.id)
                runner.start()
                AppLog.i("${src.name}: board $id on ${cfg.radio.label}, uuid ${src.uuid}")
            }
            DeviceKind.RTL -> {
                val cfg = Settings.rtlConfig(id)
                if (!cfg.enabled) return
                val src = RtlSource(this, id, cfg, s.nodeName, s.useGps)
                val runner = SourceRunner(src.name, { Settings.app.value.endpoint() }, src) { st ->
                    CaptureState.edit(src.id, src) { it.copy(kismet = st) }
                }
                running[key] = Running(runner) { why -> stopSource(runner, src.id, why) { src.shutdown() } }
                CaptureState.hold(src.id)
                runner.start()
                AppLog.i("${src.name}: dongle $id, ${cfg.rtlMode.label}, on ${cfg.frequency}, ${cfg.gainDb?.let { "gain $it dB" } ?: "automatic gain"}, uuid ${src.uuid}")
            }
        }
    }

    /**
     * Ends one source: its connection (telling Kismet why), then the source itself, which lets
     * its device go; only then is the device no longer held, for the flasher. The wait covers the
     * end of the connection (the board's threads, rtl_433, and the websocket's close).
     */
    private fun stopSource(runner: SourceRunner, statusId: String, why: String, shutdown: () -> Unit) {
        try {
            runner.shutdown(why)
            runner.join(RUNNER_JOIN_MS)
            shutdown()
        } finally {
            CaptureState.release(statusId)
            // A start that waited for this one (startSource) goes now, in whichever capture is on.
            // Only then: a rescan sent with no capture running would start a service for nothing.
            if (CaptureState.takeDeferred(statusId) && CaptureState.running.value) rescan(applicationContext)
        }
    }

    private fun stopCapture() {
        val all = synchronized(lifecycle) {
            if (!active) return
            active = false
            running.values.toList().also { running.clear() }
        }
        handler.removeCallbacks(tick)
        try { unregisterReceiver(usbReceiver) } catch (_: Exception) {}
        // Each one closes its own connection and lets its device go
        val threads = all.map { r -> Thread { r.stop("the phone stopped the capture") }.apply { start() } }
        threads.forEach { it.join(RUNNER_JOIN_MS + 5000) }
        PhoneGps.stop()
        wakeLock?.let { if (it.isHeld) it.release() }
        wakeLock = null
        wifiLock?.let { if (it.isHeld) it.release() }
        wifiLock = null
        CaptureState.setRunning(false)
        AppLog.i("capture stopped")
    }

    override fun onDestroy() {
        stopCapture()
        // Not shutdownNow(): an interrupt in the middle of a source's stop would leave its device
        // held. Queued tasks return at once (the capture is no longer active); one under way ends.
        worker.shutdown()
        super.onDestroy()
    }

    private fun notifyStatus() {
        if (!active) return
        val sources = CaptureState.sources.value.values.filterNot { it.notRunning }
        val packets = sources.sumOf { it.packets }
        val open = sources.count { it.kismet.startsWith("open") }
        val text = "${sources.size} sources, $open open in Kismet, $packets packets"
        getSystemService(NotificationManager::class.java).notify(NOTIFICATION_ID, notification(text))
    }

    private fun notification(text: String): Notification {
        val open = PendingIntent.getActivity(
            this, 0, Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE,
        )
        val stop = PendingIntent.getService(
            this, 1, Intent(this, CaptureService::class.java).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE,
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat_capture)
            .setContentTitle("Capturing for Kismet")
            .setContentText(text)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(open)
            .addAction(0, "Stop", stop)
            .build()
    }

    companion object {
        const val ACTION_START = "io.github.oshrialmog.kismetremote.START"
        const val ACTION_STOP = "io.github.oshrialmog.kismetremote.STOP"
        const val ACTION_RESCAN = "io.github.oshrialmog.kismetremote.RESCAN"
        const val ACTION_RESTART = "io.github.oshrialmog.kismetremote.RESTART"
        private const val EXTRA_KIND = "kind"
        private const val EXTRA_ID = "id"
        const val CHANNEL_ID = "capture"
        private const val NOTIFICATION_ID = 1
        /**
         * How long a source's stop waits for its runner: the connection's end, the board's threads
         * (up to 5 s) or rtl_433 (2 s), and the websocket's close (3 s)
         */
        private const val RUNNER_JOIN_MS = 10_000L

        fun createChannel(context: Context) {
            val nm = context.getSystemService(NotificationManager::class.java)
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL_ID, context.getString(R.string.notification_channel), NotificationManager.IMPORTANCE_LOW),
            )
        }

        fun start(context: Context) =
            ContextCompat.startForegroundService(context, Intent(context, CaptureService::class.java).setAction(ACTION_START))

        fun stop(context: Context) =
            context.startService(Intent(context, CaptureService::class.java).setAction(ACTION_STOP))

        fun rescan(context: Context) =
            context.startService(Intent(context, CaptureService::class.java).setAction(ACTION_RESCAN))

        /** Restarts one device's source with its current settings; nothing when the capture is not running. */
        fun restartSource(context: Context, kind: DeviceKind, id: String) {
            if (!CaptureState.running.value) return
            context.startService(
                Intent(context, CaptureService::class.java).setAction(ACTION_RESTART)
                    .putExtra(EXTRA_KIND, kind.name).putExtra(EXTRA_ID, id),
            )
        }
    }
}
