package io.github.oshrialmog.kismetremote.kismet

import io.github.oshrialmog.kismetremote.source.Hopper
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The frames must be byte for byte the ones the Python helper (esp32c5_kismet/kismet_v3.py) sends,
 * which are capture_framework.c's. The expected bytes below were made with that module, e.g.
 * kismet_v3.datareport(10, 127, 1790000000, 123456, 40, bytes(range(40)), freq_khz=2437000).hex().
 */
class KismetV3Test {

    private fun hex(b: ByteArray) = b.joinToString("") { "%02x".format(it) }
    private fun bytes(n: Int) = ByteArray(n) { it.toByte() }

    @Test fun pong() = assertEquals("decafbada9a9000300000000000300000000004d", hex(KismetV3.pong(77)))

    @Test fun message() = assertEquals(
        "decafbada9a900030000001b000500000000000582010202b6626f61726420636170747572696e6720287769666929",
        hex(KismetV3.message(5, "board capturing (wifi)", KismetV3.MSG_INFO)),
    )

    @Test fun error() = assertEquals("decafbada9a900030000000c00060001000000008101a96974206661696c6564", hex(KismetV3.error(0, "it failed")))

    @Test fun shutdown() = assertEquals("decafbada9a900030000000d00040000000000098101aa6e6f2063617074757265", hex(KismetV3.shutdown(9, "no capture")))

    @Test fun newsource() = assertEquals(
        "decafbada9a900030000006000130000000000028301d92c657370333263352d4141424243434444454546463a6e616d653d7331302d656566662c6d6f64653d7769666902a76573703332633503d92445354335303030312d303030302d303030302d303030302d414142424343444445454646",
        hex(KismetV3.newsource(2, "esp32c5-AABBCCDDEEFF:name=s10-eeff,mode=wifi", "esp32c5", "E5C50001-0000-0000-0000-AABBCCDDEEFF")),
    )

    @Test fun probereport() = assertEquals(
        "decafbada9a9000300000042000b0001000000038303a00103028404a97573623a41413a424203d921457370726573736966205553422d53657269616c2d4a544147202841413a42422905a1360693a131a136a23131",
        hex(KismetV3.probereport(3, true, "", "usb:AA:BB", "Espressif USB-Serial-JTAG (AA:BB)", "6", listOf("1", "6", "11"))),
    )

    @Test fun openreport() = assertEquals(
        "decafbada9a900030000004e000d0001000000048a09a00104027f0aa2763108d92445354335303030312d303030302d303030302d303030302d41414242434344444545464603a67573623a414107a2687705a1360493a131a136a23131068106c2",
        hex(KismetV3.openreport(4, true, "", 127, "v1", "E5C50001-0000-0000-0000-AABBCCDDEEFF", "usb:AA", "hw", "6", listOf("1", "6", "11"), hopping = false)),
    )

    @Test fun openreportFailure() = assertEquals(
        "decafbada9a9000300000013000d0000000000048409a86e6f20626f617264010402000aa27631",
        hex(KismetV3.openreport(4, false, "no board", 0, "v1")),
    )

    @Test fun configreportHop() = assertEquals(
        "decafbada9a900030000001c001200010000000882010803860593a131a136a2313101ca40a0000002c3040a03040601",
        hex(KismetV3.configreport(8, true, null, hop = KismetV3.Hop(listOf("1", "6", "11"), 5.0, true, 10, 4))),
    )

    @Test fun configreportChannel() = assertEquals(
        "decafbada9a900030000000f00120001000000088304a772656675736564010802a136",
        hex(KismetV3.configreport(8, true, "refused", channel = "6")),
    )

    @Test fun datareportWifi() = assertEquals(
        "decafbada9a9000300000046001000000000000a82028105ce00252f880485017f02ce6ab13b8003ce0001e240042806c428000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f2021222324252627",
        hex(KismetV3.datareport(10, 127, 1790000000, 123456, 40, bytes(40), freqKhz = 2437000)),
    )

    /** kismet_v3.datareport(12, 127, 1790000000, 654321, 40, bytes(range(40)), channel="180", freq_khz=5900000) */
    @Test fun datareportIts() = assertEquals(
        "decafbada9a900030000004b001000000000000c82028207a331383005ce005a06e00485017f02ce6ab13b8003ce0009fbf1042806c428000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f2021222324252627",
        hex(KismetV3.datareport(12, 127, 1790000000, 654321, 40, bytes(40), channel = "180", freqKhz = 5900000)),
    )

    @Test fun datareportZigbee() = assertEquals(
        "decafbada9a9000300000039001000000000000b82028307a2313501ceffffffc405ce002500a8048501cce602ce6ab13b800305041406c4144188000000000000000000000000000000000000",
        hex(
            KismetV3.datareport(
                11, 230, 1790000000, 5, 20, byteArrayOf(0x41, 0x88.toByte()) + ByteArray(18),
                channel = "15", dbm = -60, freqKhz = 2425000,
            ),
        ),
    )

    @Test fun gpsBlockIsReadable() {
        val gps = KismetV3.GpsFix(33.0807, 35.132, 63.5f, 3, 0f, 0f, 4.2f, 1790000000, 500000, "s10-gps")
        val fr = KismetV3.decode(KismetV3.jsonreport(12, "RTL433", 1790000001, 7, "{\"model\":\"x\"}", gps))
        assertEquals(KismetV3.KDS_PACKET, fr.type)
        val g = fr[KismetV3.DATAREPORT_FIELD_GPSBLOCK] as Map<*, *>
        assertEquals(33.0807, g[1L] as Double, 0.0)         // lat: a double, as Kismet reads it
        assertEquals(63.5f, g[3L] as Float, 0f)              // alt: a float
        assertEquals(3L, g[4L])                              // fix
        assertEquals(1790000000L, g[8L])                     // ts_s and ts_us, which Kismet requires
        assertEquals(500000L, g[9L])
        val j = fr[KismetV3.DATAREPORT_FIELD_JSONBLOCK] as Map<*, *>
        assertEquals("RTL433", j[1L])
        assertEquals("{\"model\":\"x\"}", j[4L])
    }

    @Test fun parsesAHopRequest() {
        val req = KismetV3.frame(
            KismetV3.KDS_CONFIGREQ, 21, 0,
            linkedMapOf(KismetV3.CONFIGREQ_FIELD_CHANHOPBLOCK to linkedMapOf(5 to listOf("1", "6"), 1 to 5.0f, 2 to true, 4 to 10)),
        )
        val parsed = KismetV3.parseConfigreq(KismetV3.decode(req)) as KismetV3.ConfigRequest.Hop
        assertEquals(listOf("1", "6"), parsed.hop.channels)
        assertEquals(5.0, parsed.hop.rate!!, 0.0)
        assertEquals(true, parsed.hop.shuffle)
        assertEquals(10, parsed.hop.offset)
        assertNull(parsed.hop.skip)
    }

    @Test fun channelWinsOverHop() {
        val req = KismetV3.frame(KismetV3.KDS_CONFIGREQ, 1, 0, linkedMapOf(1 to "6HT40", 2 to linkedMapOf(5 to listOf("1"))))
        assertEquals(KismetV3.ConfigRequest.Channel("6HT40"), KismetV3.parseConfigreq(KismetV3.decode(req)))
    }

    @Test fun answersALegacyPing() {
        val v2 = java.nio.ByteBuffer.allocate(48).putInt(0xDECAFBAD.toInt()).putShort(0xABCD.toShort()).putShort(2).putInt(0)
            .put("PING".toByteArray()).position(44).let { (it as java.nio.ByteBuffer).putInt(99) }.array()
        val fr = KismetV3.decode(v2)
        assertEquals(KismetV3.CMD_PING, fr.type)
        assertEquals(99L, fr.seqno)
    }

    @Test fun msgpackRoundTrip() {
        val v = linkedMapOf(1L to -1L, 2L to -200L, 3L to 70000L, 4L to "x".repeat(40), 5L to listOf(true, false, null), 6L to 1.5)
        assertEquals(v, MsgPack.unpack(MsgPack.pack(v)))
    }

    /** The walks of the Python helper's Hopper, which copies capture_framework.c's quirks. */
    @Test fun hopperWalksAsTheC() {
        val shuffled = Hopper((1..11).map { it.toString() }, 5.0, true, 4, 3) {}
        assertEquals(
            listOf("4", "8", "2", "6", "10", "3", "7", "11", "4", "8", "1", "5", "9", "2", "6", "10", "3", "7", "11", "4", "8", "1", "5", "9"),
            List(24) { shuffled.nextChannel() },
        )
        val plain = Hopper(listOf("1", "6", "11"), 5.0, false, 4, 1) {}
        assertEquals(listOf("6", "11", "6", "11", "11", "1", "6"), List(7) { plain.nextChannel() })
        assertEquals(200, plain.intervalMs())
        assertTrue(Hopper(listOf("1"), 100.0, false, 1, 0) {}.intervalMs() >= 50)
    }
}
