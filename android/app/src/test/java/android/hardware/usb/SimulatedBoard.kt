package android.hardware.usb

import android.content.Context
import android.content.ContextWrapper
import io.github.oshrialmog.kismetremote.esp.Channels
import io.github.oshrialmog.kismetremote.esp.Radio
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.ArrayDeque
import java.util.concurrent.ConcurrentHashMap

/**
 * USB as a real BoardLink thread sees it in unit tests: [context]'s UsbManager lists the boards
 * plugged in, each an Espressif USB-Serial-JTAG device (303a:1001) whose serial number is its MAC,
 * with a CDC data interface and its two bulk endpoints, and opens a board as its
 * [SimulatedBoard]. The app has permission for every board. In this package because the stubs'
 * constructors are package-private.
 */
class FakeUsb {
    private val devices = ConcurrentHashMap<String, Device>()  // by device name

    private val manager = object : UsbManager() {
        override fun getDeviceList(): HashMap<String, UsbDevice> = HashMap<String, UsbDevice>(devices)
        override fun hasPermission(device: UsbDevice?): Boolean = true
        override fun openDevice(device: UsbDevice?): UsbDeviceConnection? = (device as? Device)?.board?.takeIf { !it.unplugged }
    }

    val context: Context = object : ContextWrapper(null) {
        override fun getSystemService(name: String): Any? = if (name == Context.USB_SERVICE) manager else null
    }

    /** The board is plugged in, at [deviceName] on the bus */
    fun plug(deviceName: String, mac: String, board: SimulatedBoard) {
        board.unplugged = false
        devices[deviceName] = Device(deviceName, mac, board)
    }

    /** The board at [deviceName] is pulled out: gone from the bus, and its port reads and writes nothing */
    fun unplug(deviceName: String) {
        devices.remove(deviceName)?.board?.unplugged = true
    }

    private class Device(private val name: String, private val mac: String, val board: SimulatedBoard) : UsbDevice() {
        private val data = DataInterface()
        override fun getDeviceName(): String = name
        override fun getSerialNumber(): String = mac
        override fun getVendorId(): Int = 0x303A
        override fun getProductId(): Int = 0x1001
        override fun getInterfaceCount(): Int = 1
        override fun getInterface(index: Int): UsbInterface = data
    }

    private class DataInterface : UsbInterface() {
        private val endpoints = listOf(BulkEndpoint(UsbConstants.USB_DIR_IN), BulkEndpoint(UsbConstants.USB_DIR_OUT))
        override fun getId(): Int = 1
        override fun getInterfaceClass(): Int = UsbConstants.USB_CLASS_CDC_DATA
        override fun getEndpointCount(): Int = endpoints.size
        override fun getEndpoint(index: Int): UsbEndpoint = endpoints[index]
    }

    private class BulkEndpoint(private val direction: Int) : UsbEndpoint() {
        override fun getType(): Int = UsbConstants.USB_ENDPOINT_XFER_BULK
        override fun getDirection(): Int = direction
    }
}

/**
 * A board's USB connection that does with what the app writes what the sniffer firmware does. A
 * MODE for another radio it has reboots it: its boot messages, then deaf for [bootMs], on that
 * radio's first channel. A MODE for the radio it is on, or for V2X on a board without the mode
 * ([hasIts] false: firmware from before it, or an ESP32-S3), is ignored. CHANNELS sets its
 * channels, and START answers with the marker, its nonce and the PCAP header in the radio's link
 * type, then a record for every read. [panic] reboots it unasked, onto the radio it is on. Every
 * line the app wrote is in [heard], with whether the board was deaf to it. It never transmits:
 * there is no radio.
 *
 * A START's NGV= is answered after the nonce as the firmware answers it, the word on V2X (OFF,
 * CAND or ALL) and NO on any other radio, unless [hasNgv] is false (firmware from before the
 * detector: a plain marker); with the detector on, [ngvStats] follows the PCAP header, as its
 * first stats record. Each answer is in [ngvAnswers].
 */
class SimulatedBoard(
    private val hasIts: Boolean,
    mode: String,
    private val bootMs: Long = 400,
    private val hasNgv: Boolean = true,
    private val ngvStats: ByteArray? = null,
) : UsbDeviceConnection() {
    class Line(val atMs: Long, val text: String, val deaf: Boolean) {
        override fun toString() = "$atMs ${if (deaf) "(deaf) " else ""}$text"
    }

    private val lock = Object()
    private val out = ArrayDeque<Byte>()
    private val partial = StringBuilder()
    private val lines = mutableListOf<Line>()
    private val t0 = System.nanoTime()
    private var deafUntil = 0L

    @Volatile var mode: String = mode
        private set
    @Volatile var channels: List<Int> = listOf(radio(mode).initialChannel)
        private set
    @Volatile var streaming = false
        private set
    @Volatile var unplugged = false
    val ngvAnswers: MutableList<String> = java.util.Collections.synchronizedList(mutableListOf<String>())

    private fun now() = (System.nanoTime() - t0) / 1_000_000
    private fun radio(word: String) = Radio.entries.first { it.modeCommand == word }
    private fun emit(bytes: ByteArray) { for (b in bytes) out.add(b) }

    fun heard(): List<Line> = synchronized(lock) { lines.toList() }

    /** An unexpected reset (a panic, a brownout): back on the radio it is on, deaf for a while */
    fun panic() = synchronized(lock) { reboot(mode) }

    private fun reboot(newMode: String) {
        mode = newMode
        streaming = false
        channels = listOf(radio(newMode).initialChannel)
        deafUntil = now() + bootMs
        partial.setLength(0)
        out.clear()
        emit("ESP-ROM:esp32c5-eco2-20250121\r\nrst:0xc (SW_CPU),boot:0x18 (SPI_FAST_FLASH_BOOT)\r\n".toByteArray())
    }

    private fun line(text: String) {
        val deaf = now() < deafUntil
        lines += Line(now(), text, deaf)
        if (deaf) return
        val words = text.trim().split(" ")
        when (words[0]) {
            "MODE" -> {
                val word = words.getOrNull(1) ?: return
                if (word == mode || (word == "ITS" && !hasIts)) return
                reboot(word)
            }
            "CHANNELS" -> runCatching { Channels.parseSpec(words[1], radio(mode)) }.getOrNull()?.let { channels = it }
            "START" -> {
                streaming = true
                val asked = words.getOrNull(3)?.takeIf { it.startsWith("NGV=") }?.removePrefix("NGV=")
                val answer = if (asked == null || !hasNgv) null else if (mode == "ITS" && asked in listOf("OFF", "CAND", "ALL")) asked else "NO"
                answer?.let { ngvAnswers += it }
                emit("\n<<START>> ${words[2]}${answer?.let { " NGV=$it" } ?: ""}\n".toByteArray(Charsets.US_ASCII))
                emit(globalHeader(radio(mode).linktype))
                if (answer == "CAND" || answer == "ALL") ngvStats?.let { emit(pcapRecord(it)) }
            }
        }
    }

    private fun globalHeader(linktype: Int): ByteArray =
        ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(0xA1B2C3D4.toInt()).putShort(2).putShort(4).putInt(0).putInt(0).putInt(65535).putInt(linktype).array()

    /** A record as the firmware sends it: the 16-byte radiotap header, on the channel it is on, then a frame */
    private fun record(): ByteArray {
        val ch = channels.first()
        val (freq, flags) = when {
            mode == "ITS" -> 5000 + 5 * ch to 0x4140
            ch <= 14 -> 2407 + 5 * ch to 0x00A0
            else -> 5000 + 5 * ch to 0x0140
        }
        val payload = ByteBuffer.allocate(16 + 24).order(ByteOrder.LITTLE_ENDIAN)
            .put(0).put(0).putShort(16).putInt(0x6A).put(0).put(0)
            .putShort(freq.toShort()).putShort(flags.toShort()).put(-70).put(-96)
            .put(0x80.toByte()).array()
        return pcapRecord(payload)
    }

    private fun pcapRecord(payload: ByteArray): ByteArray {
        val us = ((System.nanoTime() / 1000) % 1_000_000).toInt()
        return ByteBuffer.allocate(16 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(1790000000).putInt(us).putInt(payload.size).putInt(payload.size).put(payload).array()
    }

    override fun claimInterface(intf: UsbInterface?, force: Boolean): Boolean = true

    override fun releaseInterface(intf: UsbInterface?): Boolean = true

    override fun close() {}

    /** What the app writes, a line at a time */
    override fun bulkTransfer(endpoint: UsbEndpoint?, buffer: ByteArray?, offset: Int, length: Int, timeout: Int): Int {
        if (unplugged) return -1
        synchronized(lock) {
            for (c in String(buffer!!, offset, length, Charsets.US_ASCII)) {
                if (c == '\n') {
                    line(partial.toString())
                    partial.setLength(0)
                } else {
                    partial.append(c)
                }
            }
        }
        return length
    }

    /** What the app reads: what the board has sent, or after a short wait nothing (-1, as Android says it) */
    override fun bulkTransfer(endpoint: UsbEndpoint?, buffer: ByteArray?, length: Int, timeout: Int): Int {
        Thread.sleep(5)
        synchronized(lock) {
            if (unplugged) return -1
            if (out.isEmpty() && streaming && now() >= deafUntil) emit(record())
            if (out.isEmpty()) return -1
            val n = minOf(length, out.size)
            for (i in 0 until n) buffer!![i] = out.poll()!!
            return n
        }
    }
}
