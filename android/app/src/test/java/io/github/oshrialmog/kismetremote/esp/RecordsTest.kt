package io.github.oshrialmog.kismetremote.esp

import io.github.oshrialmog.kismetremote.source.EspSource
import io.github.oshrialmog.kismetremote.source.RtlSource
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class RecordsTest {

    private fun hexBytes(s: String) = s.replace(" ", "").chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    /** The test vector of the wiki's Firmware-Protocol page: ADV_IND from a random address, "ESP". */
    @Test fun btleCrcVector() {
        assertEquals(0x26c0f1, Records.btleAdvCrc(hexBytes("40 0e 11 22 33 44 55 c6 02 01 06 04 09 45 53 50")))
    }

    @Test fun btleRecordFromOldFirmwareGetsItsCrc() {
        val pdu = hexBytes("40 0e 11 22 33 44 55 c6 02 01 06 04 09 45 53 50")
        val phdr = ByteArray(10).also { it[8] = 0x13 }  // flags 0x0013: no CRC checked
        val record = phdr + hexBytes("d6 be 89 8e") + pdu + ByteArray(3)
        val (fixed, changed) = Records.fixBtle(record)!!
        assertTrue(changed)
        assertArrayEquals(hexBytes("f1 c0 26"), fixed.copyOfRange(fixed.size - 3, fixed.size))
        assertEquals(0x0C13, (fixed[8].toInt() and 0xFF) or ((fixed[9].toInt() and 0xFF) shl 8))
        // current firmware's records go through as they are
        val (same, changed2) = Records.fixBtle(fixed)!!
        assertFalse(changed2)
        assertArrayEquals(fixed, same)
        assertNull(Records.fixBtle(ByteArray(10)))
    }

    /** The firmware's 16-byte radiotap header: Flags, Channel, signal and noise. */
    @Test fun radiotapFrequency() {
        val rt = ByteBuffer.allocate(16 + 24).order(ByteOrder.LITTLE_ENDIAN)
            .put(0).put(0).putShort(16).putInt(0x6A).put(0).put(0).putShort(5180).putShort(0x140).put(-60).put(-95).array()
        assertEquals(5_180_000L, Records.radiotapFreqKhz(rt))
        assertEquals(0L, Records.radiotapFreqKhz(ByteArray(4)))
    }

    /** The firmware's 48-byte TAP header (wiki: Firmware-Protocol, 802.15.4 records). */
    @Test fun tapHeaderUnwrapped() {
        val tap = ByteBuffer.allocate(48 + 5).order(ByteOrder.LITTLE_ENDIAN)
        tap.put(0).put(0).putShort(48)
        tap.putShort(0).putShort(1).put(0).put(0).put(0).put(0)                   // FCS type
        tap.putShort(1).putShort(4).putFloat(-61.6f)                             // RSS
        tap.putShort(3).putShort(3).putShort(20).put(0).put(0)                   // channel 20, page 0
        tap.putShort(10).putShort(1).put(200.toByte()).put(0).put(0).put(0)     // LQI
        tap.putShort(5).putShort(8).putLong(123456789L)                         // SOF timestamp
        tap.put(byteArrayOf(0x41, 0x88.toByte(), 1, 2, 3))
        val t = Records.rewrapTap(tap.array())!!
        assertEquals(20, t.channel)
        assertEquals(48, t.headerLen)
        assertEquals(-62, Records.cRound(t.rss!!))
        assertArrayEquals(byteArrayOf(0x41, 0x88.toByte(), 1, 2, 3), t.frame)
        assertEquals(2_450_000L, Records.zigbeeFreqKhz(20))
    }

    @Test fun channelNumbersAsTheCHelperReadsThem() {
        assertEquals(6L, EspSource.channelNumber("6HT40"))
        assertEquals(4294967295L, EspSource.channelNumber(" -1"))
        assertNull(EspSource.channelNumber("abc"))
    }

    @Test fun rtl433Identity() {
        // what Kismet's capture_sdr_rtl433_v2.c makes for this dongle (and Python's zlib.adler32 agrees)
        assertEquals("5E750814-0000-0000-0000-0000811A07DE", RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000315"))
        // and capture_sdr_rtladsb_v2.c's, for the same dongle on ADS-B
        assertEquals(
            "68B20914-0000-0000-0000-0000811F07DF",
            RtlSource.kismetUuid("Realtek", "RTL2838UHIDIR", "00000433", "kismet_cap_sdr_rtladsb"),
        )
        assertEquals("last: DF17 ICAO 4D2023", RtlSource.adsbSummary("*8d4d202358792453ef858bae7fc9;"))
        assertEquals("last: DF11 ICAO 4D2023", RtlSource.adsbSummary("*5d4d20237a55a6;"))
        assertNull(RtlSource.adsbSummary("*2e00000000000000;"))
        assertEquals(1_090_000_000L, RtlSource.parseHz("1090M"))
        assertEquals(433_920_000L, RtlSource.parseHz("433.92M"))
        assertEquals(868_300_000L, RtlSource.parseHz("868.3MHz"))
        assertEquals(315_000_000L, RtlSource.parseHz("315000000"))
        assertNull(RtlSource.parseHz("fast"))
        assertEquals(listOf("-g", "40", "-R", "a b"), RtlSource.splitArgs("-g 40 -R \"a b\""))
    }
}
