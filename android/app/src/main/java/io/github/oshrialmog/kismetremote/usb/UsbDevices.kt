package io.github.oshrialmog.kismetremote.usb

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbManager
import android.os.Build
import androidx.core.content.ContextCompat
import io.github.oshrialmog.kismetremote.AppLog
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/** What a USB device on the hub is to the app. */
enum class DeviceKind { ESP, RTL }

/**
 * One device the app can use. [id] is what it is known by across replugging and reboots: an ESP
 * board's MAC (which it reports as its USB serial number) or an RTL-SDR dongle's serial number.
 */
data class FoundDevice(val kind: DeviceKind, val id: String, val device: UsbDevice?, val hasPermission: Boolean) {
    val title: String
        get() = when (kind) {
            DeviceKind.ESP -> "ESP32 board $id"
            DeviceKind.RTL -> "RTL-SDR ${device?.productName ?: "dongle"} $id"
        }
}

object UsbDevices {
    const val ESPRESSIF_VID = 0x303A
    const val USB_JTAG_SERIAL_PID = 0x1001

    /** librtlsdr's known_devices (src/librtlsdr.c), as vendor shl 16 or product. */
    private val RTL_IDS: Set<Int> = listOf(
        0x0bda to 0x2832, 0x0bda to 0x2838, 0x0413 to 0x6680, 0x0413 to 0x6f0f, 0x0458 to 0x707f,
        0x0ccd to 0x00a9, 0x0ccd to 0x00b3, 0x0ccd to 0x00b4, 0x0ccd to 0x00b5, 0x0ccd to 0x00b7,
        0x0ccd to 0x00b8, 0x0ccd to 0x00b9, 0x0ccd to 0x00c0, 0x0ccd to 0x00c6, 0x0ccd to 0x00d3,
        0x0ccd to 0x00d7, 0x0ccd to 0x00e0, 0x1554 to 0x5020, 0x15f4 to 0x0131, 0x15f4 to 0x0133,
        0x185b to 0x0620, 0x185b to 0x0650, 0x185b to 0x0680, 0x1b80 to 0xd393, 0x1b80 to 0xd394,
        0x1b80 to 0xd395, 0x1b80 to 0xd397, 0x1b80 to 0xd398, 0x1b80 to 0xd39d, 0x1b80 to 0xd3a4,
        0x1b80 to 0xd3a8, 0x1b80 to 0xd3af, 0x1b80 to 0xd3b0, 0x1d19 to 0x1101, 0x1d19 to 0x1102,
        0x1d19 to 0x1103, 0x1d19 to 0x1104, 0x1f4d to 0xa803, 0x1f4d to 0xb803, 0x1f4d to 0xc803,
        0x1f4d to 0xd286, 0x1f4d to 0xd803,
    ).map { (v, p) -> (v shl 16) or p }.toSet()

    private val MAC_RE = Regex("(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}")

    fun isEsp(d: UsbDevice) = d.vendorId == ESPRESSIF_VID && d.productId == USB_JTAG_SERIAL_PID
    fun isRtl(d: UsbDevice) = ((d.vendorId shl 16) or d.productId) in RTL_IDS

    fun manager(context: Context): UsbManager = context.getSystemService(Context.USB_SERVICE) as UsbManager

    /** The serial number, or null where Android will not say it before the app has the device. */
    fun serialOf(m: UsbManager, d: UsbDevice): String? = try {
        if (m.hasPermission(d)) d.serialNumber else null
    } catch (e: SecurityException) {
        null
    }

    /** An ESP board's MAC from its USB serial number, as board.py's board_mac() reads it. */
    fun macOf(serial: String?): String? {
        val s = serial?.trim() ?: return null
        return if (MAC_RE.matches(s)) s.replace('-', ':').uppercase() else null
    }

    /**
     * The id a device is known by. Before the app has permission, Android hides the serial number;
     * the device's bus address stands in until then.
     */
    fun idOf(m: UsbManager, d: UsbDevice): String {
        val serial = serialOf(m, d)
        return when {
            isEsp(d) -> macOf(serial) ?: serial ?: "usb:${d.deviceName}"
            else -> serial?.takeIf { it.isNotBlank() } ?: "usb:${d.deviceName}"
        }
    }

    fun list(context: Context): List<FoundDevice> {
        val m = manager(context)
        return m.deviceList.values
            .filter { isEsp(it) || isRtl(it) }
            .sortedBy { it.deviceName }
            .map { FoundDevice(if (isEsp(it)) DeviceKind.ESP else DeviceKind.RTL, idOf(m, it), it, m.hasPermission(it)) }
    }

    /** The device of this kind that is known by this id now, wherever it is on the bus. */
    fun find(context: Context, kind: DeviceKind, id: String): UsbDevice? =
        list(context).firstOrNull { it.kind == kind && it.id == id }?.device

    fun isAttached(context: Context, device: UsbDevice): Boolean = manager(context).deviceList.containsKey(device.deviceName)

    // ------------------------------------------------------------------------------------------
    // Permission
    // ------------------------------------------------------------------------------------------

    private const val ACTION_PERMISSION = "io.github.oshrialmog.kismetremote.USB_PERMISSION"
    private val pending = ConcurrentHashMap<String, CountDownLatch>()
    private val requestLock = Object()
    @Volatile private var receiverRegistered = false

    private fun ensureReceiver(context: Context) {
        if (receiverRegistered) return
        synchronized(this) {
            if (receiverRegistered) return
            val receiver = object : BroadcastReceiver() {
                override fun onReceive(c: Context, intent: Intent) {
                    val device: UsbDevice? = if (Build.VERSION.SDK_INT >= 33) {
                        intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
                    } else {
                        @Suppress("DEPRECATION") intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
                    }
                    val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                    AppLog.i("USB permission for ${device?.deviceName}: ${if (granted) "granted" else "refused"}")
                    device?.let { pending.remove(it.deviceName)?.countDown() }
                }
            }
            ContextCompat.registerReceiver(
                context.applicationContext, receiver, IntentFilter(ACTION_PERMISSION), ContextCompat.RECEIVER_NOT_EXPORTED,
            )
            receiverRegistered = true
        }
    }

    /**
     * Asks for a device and waits for the answer, one dialog at a time. Returns whether the app has
     * the device. Not on the main thread.
     */
    fun requestPermission(context: Context, device: UsbDevice, timeoutS: Long = 120): Boolean {
        val m = manager(context)
        if (m.hasPermission(device)) return true
        ensureReceiver(context)
        synchronized(requestLock) {
            if (m.hasPermission(device)) return true
            val latch = CountDownLatch(1)
            pending[device.deviceName] = latch
            // The system fills in EXTRA_DEVICE and EXTRA_PERMISSION_GRANTED: mutable, and explicit
            val intent = Intent(ACTION_PERMISSION).setPackage(context.packageName)
            val flags = PendingIntent.FLAG_UPDATE_CURRENT or (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0)
            val pi = PendingIntent.getBroadcast(context, device.deviceName.hashCode(), intent, flags)
            m.requestPermission(device, pi)
            latch.await(timeoutS, TimeUnit.SECONDS)
            pending.remove(device.deviceName)
            return m.hasPermission(device)
        }
    }
}
