package io.github.oshrialmog.kismetremote.esp

import android.content.ContextWrapper
import io.github.oshrialmog.kismetremote.EspConfig
import io.github.oshrialmog.kismetremote.kismet.KismetV3
import io.github.oshrialmog.kismetremote.source.EspSource
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * V2X (ITS-G5, 802.11p) on a board: its channels, its stream in link type 147, and its records
 * as Kismet is handed them, in radiotap's 127. The frame is the owner's synthetic unsecured CAM
 * (esp32-c5-its, its-net's ItsParserTest: SHB, BTP-B port 2001), in the 16-byte radiotap header
 * the firmware writes in its ITS mode.
 */
class ItsTest {

    private fun hexBytes(s: String) = s.replace(" ", "").chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    private val cam = hexBytes(
        "08000000ffffffffffff021a2b3c4d5effffffffffffc0abaaaa0300000089471100050120500280002f0100" +
            "1400021a2b3c4d5e425b1988131fd40814bb4810856d0384333fa00007d1000002020012d687198840591897a" +
            "11000a3420258190708318f9e00384122b68402c08a8333ffe1fffa010000",
    )

    /**
     * A record as the firmware sends it in ITS mode: Wi-Fi's radiotap header (it_present 0x6A:
     * Flags 0, Channel, dBm signal, dBm noise), the Channel field the tuned channel's frequency
     * with 5 GHz, OFDM and half rate (10 MHz), then the frame without FCS.
     */
    private fun itsRecord(freqMhz: Int = 5900): ByteArray =
        ByteBuffer.allocate(16 + cam.size).order(ByteOrder.LITTLE_ENDIAN)
            .put(0).put(0).putShort(16).putInt(0x6A).put(0).put(0)
            .putShort(freqMhz.toShort()).putShort((0x0100 or 0x0040 or 0x4000).toShort()).put(-71).put(-96)
            .put(cam).array()

    private fun globalHeader(linktype: Int): ByteArray =
        ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(0xA1B2C3D4.toInt()).putShort(2).putShort(4).putInt(0).putInt(0).putInt(65535).putInt(linktype).array()

    private fun pcapRecord(tsSec: Int, tsUsec: Int, payload: ByteArray): ByteArray =
        ByteBuffer.allocate(16 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(tsSec).putInt(tsUsec).putInt(payload.size).putInt(payload.size).put(payload).array()

    @Test fun theRadio() {
        val r = Radio.ITS
        assertEquals("ITS", r.modeCommand)
        assertEquals("its", r.kismetMode)
        assertEquals(147, r.linktype)  // LINKTYPE_USER0 from the board
        assertEquals(127, r.kismetDlt)  // radiotap for Kismet
        assertEquals(4, r.uuidDigit)
        assertEquals(180, r.initialChannel)
        assertEquals("its", r.nameWord)
        assertEquals(Radio.ITS, Radio.fromKismetMode("its"))
    }

    @Test fun channels() {
        assertEquals(listOf(172, 174, 176, 178, 180, 182, 184), Channels.all(Radio.ITS))
        for (ch in listOf(170, 171, 173, 177, 179, 181, 185, 186, 6, 36, 149)) assertFalse("$ch", Channels.isValid(ch, Radio.ITS))
        // Wi-Fi's channels are as they were: 173 and 177 are Wi-Fi's, the even ones above 165 are not
        assertTrue(Channels.isValid(177, Radio.WIFI))
        assertFalse(Channels.isValid(180, Radio.WIFI))
        assertEquals(42, Channels.all(Radio.WIFI).size)
        assertEquals("1-177", Channels.formatSpec(Channels.all(Radio.WIFI), Radio.WIFI))

        assertEquals(listOf(180), Channels.parseSpec("180", Radio.ITS))
        assertEquals(Channels.all(Radio.ITS), Channels.parseSpec("172-184", Radio.ITS))
        assertEquals(listOf(176, 178, 180), Channels.parseSpec("175-181", Radio.ITS))
        assertEquals(listOf(180, 172), Channels.parseSpec("180,172,180", Radio.ITS))
        assertEquals("173 is not a V2X (ITS-G5) channel", runCatching { Channels.parseSpec("173", Radio.ITS) }.exceptionOrNull()?.message)
        assertEquals(
            "no V2X (ITS-G5) channels in the range '36-165'",
            runCatching { Channels.parseSpec("36-165", Radio.ITS) }.exceptionOrNull()?.message,
        )
        assertEquals("172-184", Channels.formatSpec(Channels.all(Radio.ITS), Radio.ITS))
        assertEquals("172,178-182", Channels.formatSpec(listOf(180, 172, 178, 182), Radio.ITS))
    }

    /** Kismet is offered the control channel alone, and those the board's channel field names. */
    @Test fun channelsOffered() {
        assertEquals(listOf(180), Channels.offered(Radio.ITS, emptyList()))
        assertEquals(listOf(172, 176, 180), Channels.offered(Radio.ITS, listOf(176, 172)))
        assertEquals(Channels.all(Radio.WIFI), Channels.offered(Radio.WIFI, listOf(6)))
        assertEquals(listOf(37), Channels.offered(Radio.BTLE, emptyList()))
    }

    @Test fun channelFieldOnARadioChange() {
        assertEquals("", Channels.keptOnRadioChange("149-177", Radio.WIFI, Radio.ITS))  // would be 172 to 176
        assertEquals("", Channels.keptOnRadioChange("172-184", Radio.ITS, Radio.WIFI))  // would be 173 and 177
        assertEquals("", Channels.keptOnRadioChange("180", Radio.ITS, Radio.ZIGBEE))
        assertEquals("", Channels.keptOnRadioChange("180", Radio.ITS, Radio.BTLE))
        // the other radios as before
        assertEquals("1-177", Channels.keptOnRadioChange("1-177", Radio.WIFI, Radio.ZIGBEE))
        assertEquals("", Channels.keptOnRadioChange("1,6,11", Radio.WIFI, Radio.ZIGBEE))
        assertEquals("", Channels.keptOnRadioChange("11-26", Radio.ZIGBEE, Radio.BTLE))
    }

    @Test fun theStreamIsInLinkType147() {
        val f = PcapFramer(Radio.ITS.linktype)
        val rec = itsRecord()
        val got = f.feed(globalHeader(147) + pcapRecord(1790000000, 5, rec))
        assertNull(f.syncLost)
        assertEquals(true, f.rightLinktype)
        assertEquals(1, got.size)
        assertArrayEquals(rec, got[0].payload)
    }

    /**
     * Firmware without the mode stays on the radio it is on, Wi-Fi's 127 here: lost sync, and
     * after the brackets that the board has no V2X, in the C helper's and board.py's words.
     */
    @Test fun firmwareWithoutTheModeIsToldApart() {
        val f = PcapFramer(Radio.ITS.linktype)
        assertTrue(f.feed(globalHeader(127) + pcapRecord(1, 1, itsRecord())).isEmpty())
        assertEquals("the board sends link type 127, not 147", f.syncLost)
        assertEquals(127, f.lostLinktype)
        assertEquals(false, f.rightLinktype)
        assertEquals(
            "lost sync (the board sends link type 127, not 147); " +
                "its firmware has no V2X (ITS-G5) mode: flash the current sniffer firmware, on an ESP32-C5 (an ESP32-S3 has no 5 GHz radio)",
            BoardLink.lostSync(Radio.ITS, f.syncLost!!, f.lostLinktype),
        )
        // A board left on Bluetooth LE answers in 256, and is said the same way
        assertEquals(
            "lost sync (the board sends link type 256, not 147); " + BoardLink.NO_ITS_MODE,
            BoardLink.lostSync(Radio.ITS, "the board sends link type 256, not 147", 256),
        )
        // The other radios say it in the other helpers' words
        assertEquals(
            "lost sync (the board sends link type 127, not 256)",
            BoardLink.lostSync(Radio.BTLE, "the board sends link type 127, not 256", 127),
        )
        f.resync()
        assertNull(f.lostLinktype)
        // Sync lost for another reason says nothing of the mode
        val bad = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN).putInt(1).putInt(2_000_000).putInt(10).putInt(10).array()
        f.feed(globalHeader(147) + bad)
        assertEquals("damaged PCAP record", f.syncLost)
        assertNull(f.lostLinktype)
        assertEquals("lost sync (damaged PCAP record)", BoardLink.lostSync(Radio.ITS, f.syncLost!!, f.lostLinktype))
    }

    @Test fun frequencyAndChannel() {
        assertEquals(5_900_000L, Records.radiotapFreqKhz(itsRecord()))
        assertEquals(5_860_000L, Records.radiotapFreqKhz(itsRecord(5860)))
        assertEquals("180", Records.itsChannel(5_900_000L))
        assertEquals("172", Records.itsChannel(5_860_000L))
        assertEquals("184", Records.itsChannel(5_920_000L))
        assertNull(Records.itsChannel(5_700_000L))  // the Wi-Fi driver's channel 140, which it reports in this mode
        assertNull(Records.itsChannel(5_905_000L))  // channel 181
        assertNull(Records.itsChannel(5_885_000L))  // Wi-Fi's 177
        assertNull(Records.itsChannel(5_900_500L))
        assertNull(Records.itsChannel(0L))
    }

    /** The record goes to Kismet as it came, as radiotap (127), with 5900 MHz and channel "180". */
    @Test fun theRecordKismetIsHanded() {
        val rec = itsRecord()
        val fr = KismetV3.decode(EspSource.radiotapReport(12, Radio.ITS, PcapRecord(1790000000, 654321, rec.size, rec), null))
        assertEquals(KismetV3.KDS_PACKET, fr.type)
        val sig = fr[KismetV3.DATAREPORT_FIELD_SIGNALBLOCK] as Map<*, *>
        assertEquals("180", sig[KismetV3.SIGNAL_FIELD_CHANNEL.toLong()])
        assertEquals(5_900_000L, sig[KismetV3.SIGNAL_FIELD_FREQ_KHZ.toLong()])
        assertNull(sig[KismetV3.SIGNAL_FIELD_SIGNAL_DBM.toLong()])  // Kismet reads it from the radiotap header
        val pkt = fr[KismetV3.DATAREPORT_FIELD_PACKETBLOCK] as Map<*, *>
        assertEquals(127L, pkt[KismetV3.PACKET_FIELD_DLT.toLong()])
        assertEquals(rec.size.toLong(), pkt[KismetV3.PACKET_FIELD_LENGTH.toLong()])
        assertArrayEquals(rec, pkt[KismetV3.PACKET_FIELD_CONTENT.toLong()] as ByteArray)

        // A Wi-Fi record's report is as it was: its frequency, no channel
        val wifi = ByteBuffer.allocate(16 + 24).order(ByteOrder.LITTLE_ENDIAN)
            .put(0).put(0).putShort(16).putInt(0x6A).put(0).put(0).putShort(5180).putShort(0x140).put(-60).put(-95).array()
        val w = KismetV3.decode(EspSource.radiotapReport(13, Radio.WIFI, PcapRecord(1, 2, wifi.size, wifi), null))
        val wsig = w[KismetV3.DATAREPORT_FIELD_SIGNALBLOCK] as Map<*, *>
        assertEquals(mapOf(KismetV3.SIGNAL_FIELD_FREQ_KHZ.toLong() to 5_180_000L), wsig)
    }

    @Test fun theSourceKismetIsOffered() {
        val mac = "AA:BB:CC:DD:EE:FF"
        val plain = EspSource(ContextWrapper(null), mac, EspConfig(Radio.ITS, name = "s10-v2x"), "s10", false)
        assertEquals("esp32c5its-AABBCCDDEEFF:name=s10-v2x,mode=its", plain.definition)
        assertEquals("E5C50004-0000-0000-0000-AABBCCDDEEFF", plain.uuid)
        plain.shutdown()
        val named = EspSource(ContextWrapper(null), mac, EspConfig(Radio.ITS, channels = "172-176"), "s10", false)
        assertEquals("esp32c5its-AABBCCDDEEFF:name=s10-eeff,mode=its,channels=\"172,174,176\"", named.definition)
        named.shutdown()
    }
}
