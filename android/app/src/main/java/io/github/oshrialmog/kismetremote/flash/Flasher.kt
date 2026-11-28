package io.github.oshrialmog.kismetremote.flash

import android.content.Context
import io.github.oshrialmog.kismetremote.AppLog
import io.github.oshrialmog.kismetremote.service.CaptureService
import io.github.oshrialmog.kismetremote.source.CaptureState
import io.github.oshrialmog.kismetremote.usb.CdcAcmPort
import io.github.oshrialmog.kismetremote.usb.DeviceKind
import io.github.oshrialmog.kismetremote.usb.UsbDevices
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import java.io.IOException
import java.util.zip.Deflater

/**
 * Flashes an ESP32 board on the hub through its native USB port, as esptool does it without its
 * flasher stub: reset into the ROM loader, sync, check the chip, compressed writes, an MD5 of each
 * region, and a reset into the new firmware.
 */
object Flasher {
    data class State(
        val running: Boolean = false,
        val board: String = "",
        val stage: String = "",
        val progress: Float = 0f,
        val chip: Chip? = null,
        val ok: Boolean? = null,
        val log: List<String> = emptyList(),
    )

    private val _state = MutableStateFlow(State())
    val state: StateFlow<State> = _state

    private const val FLASH_SIZE = 16L shl 20

    private fun say(text: String) {
        AppLog.i("flasher: $text")
        _state.value = _state.value.copy(stage = text, log = (_state.value.log + text).takeLast(60))
    }

    private fun progress(p: Float) {
        _state.value = _state.value.copy(progress = p)
    }

    /** Reads the chip of a board and resets it back into its firmware. */
    fun detect(context: Context, mac: String) = run(context, mac) { rom, _ ->
        val chip = rom.detectChip()
        _state.value = _state.value.copy(chip = chip)
        say("the board is an ${chip.label}")
    }

    /**
     * Writes [image] to the board. [prepareWifi]: send our firmware's "MODE WIFI" first, so that a
     * board left on 802.15.4 does not come back deaf to Wi-Fi (wiki: Flashing-the-Firmware).
     */
    fun flash(context: Context, mac: String, images: () -> List<FirmwareImage>, prepareWifi: Boolean) {
        var loaded: List<FirmwareImage> = emptyList()
        run(context, mac, prepareWifi, load = {
            // Every candidate is loaded and checked before the board is touched; the one for the
            // board's chip is picked once the ROM loader has said which chip that is
            say("loading the firmware")
            loaded = images()
            loaded.forEach { Firmware.checkChip(it, it.chip) }
            if (loaded.isEmpty()) throw IOException("no firmware to write")
        }) { rom, _ ->
            val chip = rom.detectChip()
            _state.value = _state.value.copy(chip = chip)
            say("the board is an ${chip.label}")
            val img = loaded.firstOrNull { it.chip == chip }
                ?: throw IOException("this firmware has no build for the ${chip.label} (only ${loaded.joinToString { it.chip.label }})")
            Firmware.checkChip(img, chip)
            rom.disableWatchdogs(chip)
            rom.spiAttach()
            rom.spiSetParams(FLASH_SIZE)
            val total = img.parts.sumOf { it.data.size }.toFloat()
            var doneBefore = 0
            for (part in img.parts.sortedBy { it.offset }) {
                // esptool pads every image to 4 bytes, and so must the MD5's length
                val data = if (part.data.size % 4 == 0) part.data else part.data + ByteArray(4 - part.data.size % 4) { 0xFF.toByte() }
                val comp = deflate(data)
                say("erasing and writing ${part.name}: ${data.size} bytes (${comp.size} compressed) at 0x%x".format(part.offset))
                rom.flashDeflBegin(data.size, comp.size, part.offset)
                val blocks = (comp.size + EspRomLoader.FLASH_WRITE_SIZE - 1) / EspRomLoader.FLASH_WRITE_SIZE
                for (seq in 0 until blocks) {
                    val from = seq * EspRomLoader.FLASH_WRITE_SIZE
                    val block = comp.copyOfRange(from, minOf(comp.size, from + EspRomLoader.FLASH_WRITE_SIZE))
                    rom.flashDeflData(block, seq)
                    progress((doneBefore + data.size.toFloat() * (seq + 1) / blocks) / total)
                }
                say("verifying ${part.name}")
                val want = Firmware.md5(data)
                val got = rom.flashMd5(part.offset, data.size)
                if (got != want) throw IOException("${part.name}: the flash reads back with MD5 $got, not $want")
                doneBefore += data.size
            }
            progress(1f)
            say("written and verified: ${img.label}")
        }
    }

    private fun run(
        context: Context, mac: String, prepareWifi: Boolean = false, load: (() -> Unit)? = null,
        body: (EspRomLoader, CdcAcmPort) -> Unit,
    ) {
        if (_state.value.running) return
        _state.value = State(running = true, board = mac)
        Thread({
            var ok = false
            try {
                load?.invoke()
                waitForCapture(mac)
                if (prepareWifi) prepareRadio(context, mac)
                val port = connect(context, mac)
                try {
                    val rom = EspRomLoader(port)
                    body(rom, port)
                    say("resetting the board into its firmware")
                    try {
                        rom.hardReset()
                    } catch (e: IOException) {
                        AppLog.w("flasher: reset: ${e.message}")
                    }
                    ok = true
                } finally {
                    port.close()
                }
                say("done. If the board does not come back, unplug it and plug it in again.")
            } catch (e: Exception) {
                AppLog.e("flasher", e)
                say("failed: ${e.message ?: e.javaClass.simpleName}")
            } finally {
                _state.value = _state.value.copy(running = false, ok = ok)
                // A capture that ran meanwhile left this board alone (it was off, or it came back
                // on USB while being flashed): now it may take it, if its switch is on
                if (CaptureState.running.value) CaptureService.rescan(context)
            }
        }, "flasher").start()
    }

    /**
     * A board switched off in a running capture is let go a moment later, on the service's
     * worker: wait for that, rather than fight the capture for the port.
     */
    private fun waitForCapture(mac: String) {
        val key = "esp:$mac"
        if (key !in CaptureState.held.value) return
        say("waiting for the capture to let the board go")
        val until = System.currentTimeMillis() + 20_000
        while (key in CaptureState.held.value) {
            if (System.currentTimeMillis() > until) {
                throw IOException("the capture still has board $mac: switch it off on the Capture tab, or stop the capture")
            }
            Thread.sleep(200)
        }
    }

    private fun openBoard(context: Context, mac: String, waitMs: Long): CdcAcmPort {
        val until = System.currentTimeMillis() + waitMs
        while (true) {
            val d = UsbDevices.find(context, DeviceKind.ESP, mac)
            if (d != null) {
                if (!UsbDevices.requestPermission(context, d, 60)) throw IOException("no permission to use board $mac")
                return CdcAcmPort.open(context, d)
            }
            if (System.currentTimeMillis() > until) throw IOException("board $mac is not plugged in")
            Thread.sleep(200)
        }
    }

    /** Our firmware's MODE WIFI, which reboots a board that is on another radio. */
    private fun prepareRadio(context: Context, mac: String) {
        say("switching the board to Wi-Fi first")
        openBoard(context, mac, 2000).use { it.write("MODE WIFI\n".toByteArray(Charsets.US_ASCII)) }
        Thread.sleep(1200)  // a board that reboots is back in about 0.53 s
    }

    /**
     * Into the ROM loader. The chip resets through its own USB port, which can make it leave the
     * bus and come back as a new device: then it is found again by its MAC and opened afresh.
     */
    private fun connect(context: Context, mac: String): CdcAcmPort {
        var port = openBoard(context, mac, 3000)
        for (attempt in 1..4) {
            say(if (attempt == 1) "resetting the board into its ROM loader" else "trying again ($attempt)")
            try {
                val rom = EspRomLoader(port)
                rom.resetIntoBootloader()
                Thread.sleep(50)
                rom.flushInput()
                repeat(10) {
                    if (rom.sync()) {
                        say("in the ROM loader")
                        return port
                    }
                }
            } catch (e: IOException) {
                AppLog.w("flasher: ${e.message}")
            }
            // The board may have left the bus in its reset: look for it again
            port.close()
            Thread.sleep(500)
            port = openBoard(context, mac, 5000)
        }
        port.close()
        throw IOException(
            "the board does not answer in its ROM loader. Hold its BOOT button while you plug it in, then try again",
        )
    }

    private fun deflate(data: ByteArray): ByteArray {
        // zlib format, as esptool's zlib.compress() makes it: the ROM inflates exactly that
        val d = Deflater(Deflater.BEST_COMPRESSION)
        d.setInput(data)
        d.finish()
        val out = java.io.ByteArrayOutputStream(data.size / 2)
        val chunk = ByteArray(65536)
        while (!d.finished()) {
            val n = d.deflate(chunk)
            out.write(chunk, 0, n)
        }
        d.end()
        return out.toByteArray()
    }
}
