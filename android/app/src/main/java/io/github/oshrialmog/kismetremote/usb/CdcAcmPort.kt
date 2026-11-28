package io.github.oshrialmog.kismetremote.usb

import android.content.Context
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbInterface
import java.io.IOException

/**
 * The serial port of an Espressif USB-Serial-JTAG device (303a:1001), straight on Android's USB
 * host API: its CDC data interface's two bulk endpoints, and SET_CONTROL_LINE_STATE on its CDC
 * control interface.
 *
 * The control lines are never touched unless asked: on this port DTR and RTS drive the chip's
 * reset and boot pins, and releasing DTR while RTS is asserted resets it (wiki: Firmware-Protocol,
 * "DTR and RTS reset the board"). [setLines] sends both lines in one request, so the chip never
 * sees a state between the old pair and the new one.
 */
class CdcAcmPort private constructor(
    val device: UsbDevice,
    private val connection: UsbDeviceConnection,
    private val control: UsbInterface?,
    private val data: UsbInterface,
    private val inEp: UsbEndpoint,
    private val outEp: UsbEndpoint,
) : AutoCloseable {
    @Volatile private var closed = false
    private val writeLock = Object()

    /**
     * Reads what has arrived, waiting up to [timeoutMs]. The count, 0 when nothing came; Android
     * says nothing more than -1 for a timeout and an error alike.
     */
    fun read(buf: ByteArray, timeoutMs: Int): Int {
        if (closed) throw IOException("port closed")
        val n = connection.bulkTransfer(inEp, buf, minOf(buf.size, MAX_TRANSFER), timeoutMs)
        return if (n < 0) 0 else n
    }

    fun write(bytes: ByteArray, timeoutMs: Int = 1000) {
        synchronized(writeLock) {
            var off = 0
            while (off < bytes.size) {
                if (closed) throw IOException("port closed")
                val len = minOf(bytes.size - off, MAX_TRANSFER)
                val n = connection.bulkTransfer(outEp, bytes, off, len, timeoutMs)
                if (n <= 0) throw IOException("write to the board failed (is it still plugged in?)")
                off += n
            }
        }
    }

    /** DTR and RTS, set together in one SET_CONTROL_LINE_STATE. */
    fun setLines(dtr: Boolean, rts: Boolean) {
        val value = (if (dtr) 1 else 0) or (if (rts) 2 else 0)
        val index = control?.id ?: data.id
        val r = connection.controlTransfer(0x21, SET_CONTROL_LINE_STATE, value, index, null, 0, 1000)
        if (r < 0) throw IOException("cannot set DTR/RTS on the board")
    }

    override fun close() {
        if (closed) return
        closed = true
        try { connection.releaseInterface(data) } catch (_: Exception) {}
        control?.let { try { connection.releaseInterface(it) } catch (_: Exception) {} }
        connection.close()
    }

    companion object {
        private const val SET_CONTROL_LINE_STATE = 0x22
        /** Android before 9 truncates a bulk transfer at 16 KiB */
        const val MAX_TRANSFER = 16384

        /** Opens the device; the app must have it already (UsbDevices.requestPermission). */
        fun open(context: Context, device: UsbDevice): CdcAcmPort {
            val m = UsbDevices.manager(context)
            if (!m.hasPermission(device)) throw IOException("no permission for ${device.deviceName}")
            var control: UsbInterface? = null
            var data: UsbInterface? = null
            for (i in 0 until device.interfaceCount) {
                val intf = device.getInterface(i)
                when (intf.interfaceClass) {
                    UsbConstants.USB_CLASS_COMM -> if (control == null) control = intf
                    UsbConstants.USB_CLASS_CDC_DATA -> if (data == null) data = intf
                }
            }
            if (data == null) throw IOException("${device.deviceName} has no CDC data interface")
            var inEp: UsbEndpoint? = null
            var outEp: UsbEndpoint? = null
            for (i in 0 until data.endpointCount) {
                val ep = data.getEndpoint(i)
                if (ep.type != UsbConstants.USB_ENDPOINT_XFER_BULK) continue
                if (ep.direction == UsbConstants.USB_DIR_IN) inEp = ep else outEp = ep
            }
            if (inEp == null || outEp == null) throw IOException("${device.deviceName} has no bulk endpoints")
            val conn = m.openDevice(device) ?: throw IOException("cannot open ${device.deviceName}")
            // force: a kernel cdc-acm driver, where the phone has one, lets go of the interfaces
            if (control != null && !conn.claimInterface(control, true)) {
                conn.close()
                throw IOException("cannot claim the control interface of ${device.deviceName}")
            }
            if (!conn.claimInterface(data, true)) {
                control?.let { conn.releaseInterface(it) }
                conn.close()
                throw IOException("cannot claim the data interface of ${device.deviceName}")
            }
            return CdcAcmPort(device, conn, control, data, inEp, outEp)
        }
    }
}
