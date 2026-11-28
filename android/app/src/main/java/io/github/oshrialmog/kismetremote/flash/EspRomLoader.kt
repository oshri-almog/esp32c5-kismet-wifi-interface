package io.github.oshrialmog.kismetremote.flash

import io.github.oshrialmog.kismetremote.usb.CdcAcmPort
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** The chips the sniffer firmware is built for, as the ROM bootloader names them. */
enum class Chip(val label: String, val chipId: Int, val bootloaderOffset: Int) {
    ESP32C5("ESP32-C5", 23, 0x2000),
    ESP32S3("ESP32-S3", 9, 0x0);

    companion object {
        fun byId(id: Int) = entries.firstOrNull { it.chipId == id }
        fun byFamily(name: String) = entries.firstOrNull { it.label.equals(name.trim(), ignoreCase = true) }
    }
}

class RomError(message: String) : IOException(message)

/**
 * The ESP32 ROM bootloader's serial protocol (esptool's documented "serial protocol"), over a
 * board's native USB-Serial-JTAG port: SLIP-framed commands, each answered with its own response,
 * and the status in the two bytes after a response's data. The ROM loader alone, no flasher stub:
 * compressed writes in 1 KiB blocks, each acknowledged once it is in flash.
 */
class EspRomLoader(private val port: CdcAcmPort) {
    private val decoder = Slip.Decoder()
    private val packets = ArrayDeque<ByteArray>()
    private val buf = ByteArray(CdcAcmPort.MAX_TRANSFER)

    class Response(val value: Long, val data: ByteArray)

    // ------------------------------------------------------------------------------------------
    // Resets (esptool's reset sequences for the USB-Serial-JTAG port)
    // ------------------------------------------------------------------------------------------

    /**
     * Into the ROM's download mode. Every state esptool's USBJTAGSerialReset passes through, in its
     * order: DTR high with RTS low selects download boot, (1,1) then (0,1) resets the chip, and
     * (0,0) lets it run, into the ROM loader.
     */
    fun resetIntoBootloader() {
        port.setLines(dtr = false, rts = false)
        Thread.sleep(100)
        port.setLines(dtr = true, rts = false)
        Thread.sleep(100)
        port.setLines(dtr = true, rts = true)
        port.setLines(dtr = false, rts = true)
        Thread.sleep(100)
        port.setLines(dtr = false, rts = false)
    }

    /** Out of the loader and into the firmware: RTS pulsed with DTR low (esptool's HardReset over USB). */
    fun hardReset() {
        port.setLines(dtr = false, rts = true)
        Thread.sleep(200)
        port.setLines(dtr = false, rts = false)
    }

    // ------------------------------------------------------------------------------------------
    // Commands
    // ------------------------------------------------------------------------------------------

    fun flushInput() {
        packets.clear()
        decoder.reset()
        val until = System.nanoTime() + 50_000_000
        while (System.nanoTime() < until && port.read(buf, 10) > 0) { /* drain */ }
        decoder.reset()
    }

    private fun send(op: Int, data: ByteArray, checksum: Long) {
        val pkt = ByteBuffer.allocate(8 + data.size).order(ByteOrder.LITTLE_ENDIAN)
        pkt.put(0x00)
        pkt.put(op.toByte())
        pkt.putShort(data.size.toShort())
        pkt.putInt(checksum.toInt())
        pkt.put(data)
        port.write(Slip.encode(pkt.array()), 2000)
    }

    private fun nextPacket(deadline: Long): ByteArray? {
        while (packets.isEmpty()) {
            val left = (deadline - System.nanoTime()) / 1_000_000
            if (left <= 0) return null
            val n = port.read(buf, minOf(left, 100L).toInt().coerceAtLeast(1))
            if (n > 0) {
                val got = mutableListOf<ByteArray>()
                decoder.feed(buf, n, got)
                packets.addAll(got)
            }
        }
        return packets.removeFirst()
    }

    /** Sends a command and waits for its response; responses to other commands are passed over. */
    fun command(op: Int, data: ByteArray = ByteArray(0), checksum: Long = 0, timeoutMs: Long = DEFAULT_TIMEOUT_MS): Response {
        send(op, data, checksum)
        val deadline = System.nanoTime() + timeoutMs * 1_000_000
        while (true) {
            val p = nextPacket(deadline) ?: throw RomError("no answer from the ROM loader to command 0x%02x".format(op))
            if (p.size < 8 || p[0].toInt() != 1) continue
            if ((p[1].toInt() and 0xFF) != op) continue
            val bb = ByteBuffer.wrap(p).order(ByteOrder.LITTLE_ENDIAN)
            val size = bb.getShort(2).toInt() and 0xFFFF
            val value = bb.getInt(4).toLong() and 0xFFFFFFFFL
            val body = p.copyOfRange(8, minOf(p.size, 8 + size))
            return Response(value, body)
        }
    }

    /**
     * A command whose status must be 0: the first of the two status bytes after [respLen] bytes of
     * data (the ROM sends two more, reserved); the second is the error code when it is not.
     */
    fun check(what: String, op: Int, data: ByteArray = ByteArray(0), checksum: Long = 0, respLen: Int = 0, timeoutMs: Long = DEFAULT_TIMEOUT_MS): Response {
        val r = command(op, data, checksum, timeoutMs)
        if (r.data.size < respLen + 2) {
            if (r.data.size >= 2 && r.data[0].toInt() != 0) throw RomError("failed to $what: ${romError(r.data[1])}")
            throw RomError("failed to $what: only ${r.data.size} bytes of status")
        }
        if (r.data[respLen].toInt() != 0) throw RomError("failed to $what: ${romError(r.data[respLen + 1])}")
        return r
    }

    private fun romError(code: Byte): String = when (code.toInt() and 0xFF) {
        0x05 -> "received message is invalid (0x05)"
        0x06 -> "failed to act on received message (0x06)"
        0x07 -> "invalid CRC in message (0x07)"
        0x08 -> "flash write error (0x08)"
        0x09 -> "flash read error (0x09)"
        0x0A -> "flash read length error (0x0a)"
        0x0B -> "deflate error (0x0b)"
        else -> "error 0x%02x".format(code.toInt() and 0xFF)
    }

    /** SYNC, and the further answers the ROM sends to it. */
    fun sync(): Boolean {
        val data = byteArrayOf(0x07, 0x07, 0x12, 0x20) + ByteArray(32) { 0x55 }
        return try {
            command(SYNC, data, timeoutMs = 100)
            // The ROM answers a SYNC eight times; the rest are collected here
            val until = System.nanoTime() + 100_000_000
            while (System.nanoTime() < until) {
                val n = port.read(buf, 20)
                if (n > 0) decoder.feed(buf, n, mutableListOf())
            }
            packets.clear()
            true
        } catch (e: RomError) {
            false
        }
    }

    private fun le(vararg words: Long): ByteArray {
        val bb = ByteBuffer.allocate(4 * words.size).order(ByteOrder.LITTLE_ENDIAN)
        words.forEach { bb.putInt(it.toInt()) }
        return bb.array()
    }

    fun readReg(addr: Long): Long = check("read register %08x".format(addr), READ_REG, le(addr)).value

    fun writeReg(addr: Long, value: Long, mask: Long = 0xFFFFFFFFL, delayUs: Long = 0) {
        check("write register %08x".format(addr), WRITE_REG, le(addr, value, mask, delayUs))
    }

    /** The chip id of GET_SECURITY_INFO, from chips whose ROM reports one (ESP32-C3 and later, S3); null otherwise. */
    fun chipIdFromSecurityInfo(): Int? = try {
        val r = check("get security info", GET_SECURITY_INFO, respLen = 20)
        ByteBuffer.wrap(r.data).order(ByteOrder.LITTLE_ENDIAN).getInt(12)
    } catch (e: RomError) {
        null
    }

    /** Which chip this is; a RomError for one the firmware is not built for. */
    fun detectChip(): Chip {
        val id = chipIdFromSecurityInfo()
        if (id != null) {
            return Chip.byId(id) ?: throw RomError("this is not an ESP32-C5 or ESP32-S3 (chip id $id); the sniffer firmware is built for those two")
        }
        val magic = readReg(CHIP_DETECT_MAGIC_REG)
        val name = when (magic) {
            0x00F01D83L -> "an ESP32"
            0x000007C6L -> "an ESP32-S2"
            0xFFF0C101L -> "an ESP8266"
            else -> "a chip with magic value %08x".format(magic)
        }
        throw RomError("this is $name; the sniffer firmware is built for the ESP32-C5 and ESP32-S3")
    }

    /**
     * The RTC watchdog and the super watchdog are not reset when the chip is reset through its
     * USB-Serial-JTAG port, and could reset it in the middle of a write: the first is turned off,
     * the second set to feed itself, as esptool's disable_watchdogs() does.
     */
    fun disableWatchdogs(chip: Chip) {
        when (chip) {
            Chip.ESP32S3 -> {
                val base = 0x60008000L
                writeReg(base + 0xB0, 0x50D83AA1L)  // RTC_CNTL_WDTWPROTECT: unlock
                writeReg(base + 0x98, 0)            // RTC_CNTL_WDTCONFIG0: off
                writeReg(base + 0xB0, 0)
                writeReg(base + 0xB8, 0x8F1D312AL)  // RTC_CNTL_SWD_WPROTECT: unlock
                writeReg(base + 0xB4, readReg(base + 0xB4) or (1L shl 31))  // SWD_AUTO_FEED_EN
                writeReg(base + 0xB8, 0)
            }
            Chip.ESP32C5 -> {
                val base = 0x600B1C00L  // LP_WDT, as on the ESP32-C6
                writeReg(base + 0x18, 0x50D83AA1L)  // LP_WDT_RWDT_WPROTECT: unlock
                writeReg(base + 0x00, 0)            // LP_WDT_RWDT_CONFIG0: off
                writeReg(base + 0x18, 0)
                writeReg(base + 0x20, 0x50D83AA1L)  // LP_WDT_SWD_WPROTECT: unlock
                writeReg(base + 0x1C, readReg(base + 0x1C) or (1L shl 18))  // SWD_AUTO_FEED_EN
                writeReg(base + 0x20, 0)
            }
        }
    }

    /** The ROM loader turns the SPI flash on only when told (hspi_arg 0: the default pins). */
    fun spiAttach() = check("attach the SPI flash", SPI_ATTACH, le(0, 0))

    /** The flash's geometry, for the ROM's bounds checks; 16 MiB covers every board it can address. */
    fun spiSetParams(totalSize: Long) =
        check("set the SPI flash parameters", SPI_SET_PARAMS, le(0, totalSize, 64 * 1024, 4 * 1024, 256, 0xFFFF))

    /**
     * Begins a compressed write of [size] bytes ([compSize] compressed) at [offset]. The ROM erases
     * the region first, which takes its time: up to 40 s per MiB, as esptool allows.
     */
    fun flashDeflBegin(size: Int, compSize: Int, offset: Int) {
        val blocks = (compSize + FLASH_WRITE_SIZE - 1) / FLASH_WRITE_SIZE
        val eraseBlocks = (size + FLASH_WRITE_SIZE - 1) / FLASH_WRITE_SIZE
        val writeSize = eraseBlocks.toLong() * FLASH_WRITE_SIZE
        val timeout = maxOf(DEFAULT_TIMEOUT_MS, (writeSize * 40_000 / (1 shl 20)))
        // The last word is "encrypted": 0, which the ROM of the ESP32-S2 and later expects
        check("begin the compressed write at 0x%x".format(offset), FLASH_DEFL_BEGIN,
            le(writeSize, blocks.toLong(), FLASH_WRITE_SIZE.toLong(), offset.toLong(), 0), timeoutMs = timeout)
    }

    fun flashDeflData(block: ByteArray, seq: Int) {
        val header = le(block.size.toLong(), seq.toLong(), 0, 0)
        check("write block $seq", FLASH_DEFL_DATA, header + block, checksum(block), timeoutMs = 10_000)
    }

    /** The MD5 of a flash region, as 32 hex digits (the ROM's form; the stub would send 16 bytes). */
    fun flashMd5(offset: Int, size: Int): String {
        val timeout = maxOf(DEFAULT_TIMEOUT_MS, size.toLong() * 8_000 / (1 shl 20))
        val r = check("read the MD5 of 0x%x".format(offset), SPI_FLASH_MD5, le(offset.toLong(), size.toLong(), 0, 0), respLen = 32, timeoutMs = timeout)
        return String(r.data, 0, 32, Charsets.US_ASCII).lowercase()
    }

    companion object {
        const val FLASH_WRITE_SIZE = 0x400
        const val DEFAULT_TIMEOUT_MS = 3000L
        const val CHIP_DETECT_MAGIC_REG = 0x40001000L

        const val FLASH_BEGIN = 0x02
        const val FLASH_DATA = 0x03
        const val FLASH_END = 0x04
        const val SYNC = 0x08
        const val WRITE_REG = 0x09
        const val READ_REG = 0x0A
        const val SPI_SET_PARAMS = 0x0B
        const val SPI_ATTACH = 0x0D
        const val FLASH_DEFL_BEGIN = 0x10
        const val FLASH_DEFL_DATA = 0x11
        const val FLASH_DEFL_END = 0x12
        const val SPI_FLASH_MD5 = 0x13
        const val GET_SECURITY_INFO = 0x14

        /** The ROM's data checksum: 0xEF xor every byte. */
        fun checksum(data: ByteArray): Long {
            var state = 0xEF
            for (b in data) state = state xor (b.toInt() and 0xFF)
            return state.toLong()
        }
    }
}
