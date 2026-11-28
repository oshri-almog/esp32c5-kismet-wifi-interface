package io.github.oshrialmog.kismetremote.flash

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Test
import java.io.IOException

class FlashTest {

    @Test fun slipRoundTrip() {
        val packet = byteArrayOf(0x00, 0x08, 0xC0.toByte(), 0xDB.toByte(), 0x55, 0xC0.toByte())
        val enc = Slip.encode(packet)
        assertArrayEquals(
            byteArrayOf(0xC0.toByte(), 0x00, 0x08, 0xDB.toByte(), 0xDC.toByte(), 0xDB.toByte(), 0xDD.toByte(), 0x55, 0xDB.toByte(), 0xDC.toByte(), 0xC0.toByte()),
            enc,
        )
        val out = mutableListOf<ByteArray>()
        val d = Slip.Decoder()
        // boot text before the packet, and the packet cut in two
        d.feed("ESP-ROM:esp32c5\r\n".toByteArray(), out = out)
        d.feed(enc.copyOfRange(0, 4), out = out)
        d.feed(enc.copyOfRange(4, enc.size), out = out)
        assertEquals(1, out.size)
        assertArrayEquals(packet, out[0])
    }

    @Test fun checksum() = assertEquals(0xEFL xor 0x01 xor 0x02, EspRomLoader.checksum(byteArrayOf(1, 2)))

    /** An image header (magic 0xE9) with the chip id at byte 12. */
    private fun header(chipId: Int) = ByteArray(32).also {
        it[0] = 0xE9.toByte()
        it[12] = chipId.toByte()
        it[13] = (chipId shr 8).toByte()
    }

    @Test fun chipOfAMergedImage() {
        val c5 = ByteArray(0x2000) { 0xFF.toByte() } + header(23)   // the C5's bootloader goes at 0x2000
        assertEquals(Chip.ESP32C5, Firmware.chipOf(c5, 0))
        assertEquals(Chip.ESP32S3, Firmware.chipOf(header(9), 0))
        assertEquals(Chip.ESP32C5, Firmware.chipOf(header(23), 0x10000))  // an app alone
        assertNull(Firmware.chipOf(ByteArray(64), 0))
    }

    @Test fun refusesAnImageForAnotherChip() {
        val s3 = FirmwareImage(Chip.ESP32S3, "s3", listOf(FirmwarePart(0, header(9), "bootloader.bin")))
        Firmware.checkChip(s3, Chip.ESP32S3)
        val e = assertThrows(IOException::class.java) { Firmware.checkChip(s3.let { FirmwareImage(Chip.ESP32C5, "x", listOf(FirmwarePart(0x2000, header(9), "b"))) }, Chip.ESP32C5) }
        assertEquals("this image is built for ESP32-S3, and the board is an ESP32-C5", e.message)
    }

    @Test fun manifestOfTheWebFlasher() {
        val manifest = """{"name":"ESP32-C5 Kismet firmware","version":"v0.1.0","builds":[
            {"chipFamily":"ESP32-C5","parts":[{"path":"firmware/x.bin?sha256=${Firmware.sha256(byteArrayOf(1, 2, 3))}","offset":0}]},
            {"chipFamily":"ESP8266","parts":[{"path":"y.bin","offset":0}]}]}"""
        val set = Firmware.parseManifest(manifest) { path ->
            assertEquals("firmware/x.bin", path)
            byteArrayOf(1, 2, 3)
        }
        assertEquals(setOf(Chip.ESP32C5), set.builds.keys)
        assertEquals(3, set.builds[Chip.ESP32C5]!!().size)
        val bad = Firmware.parseManifest(manifest) { byteArrayOf(9) }
        assertThrows(IOException::class.java) { bad.builds[Chip.ESP32C5]!!() }
    }
}
