package android.hardware.usb

import java.util.Collections

/**
 * A board's USB connection that keeps what the app writes to it, one string per bulk transfer.
 * In this package because the stub's constructor is package-private; everything else is the
 * stub's, which answers with default values in unit tests.
 */
class RecordingConnection : UsbDeviceConnection() {
    val writes: MutableList<String> = Collections.synchronizedList(mutableListOf())

    override fun bulkTransfer(endpoint: UsbEndpoint?, buffer: ByteArray?, offset: Int, length: Int, timeout: Int): Int {
        writes += String(buffer!!, offset, length, Charsets.US_ASCII)
        return length
    }

    override fun bulkTransfer(endpoint: UsbEndpoint?, buffer: ByteArray?, length: Int, timeout: Int): Int =
        bulkTransfer(endpoint, buffer, 0, length, timeout)

    override fun close() {}
}
