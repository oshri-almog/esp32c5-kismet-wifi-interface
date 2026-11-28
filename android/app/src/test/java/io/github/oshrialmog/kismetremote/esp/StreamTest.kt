package io.github.oshrialmog.kismetremote.esp

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** The stream rules of board.py, on streams as the firmware sends them (wiki: Firmware-Protocol). */
class StreamTest {

    private fun globalHeader(linktype: Int): ByteArray =
        ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(0xA1B2C3D4.toInt()).putShort(2).putShort(4).putInt(0).putInt(0).putInt(65535).putInt(linktype).array()

    private fun record(tsSec: Int, tsUsec: Int, payload: ByteArray): ByteArray =
        ByteBuffer.allocate(16 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(tsSec).putInt(tsUsec).putInt(payload.size).putInt(payload.size).put(payload).array()

    private fun stream(nonce: String?, linktype: Int, vararg records: ByteArray): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(("\n<<START>>" + (if (nonce != null) " $nonce" else "") + "\n").toByteArray())
        out.write(globalHeader(linktype))
        records.forEach { out.write(it) }
        return out.toByteArray()
    }

    @Test
    fun markerWithOurNonceAfterBootText() {
        val s = MarkerScanner()
        val rest = byteArrayOf(1, 2, 3)
        val data = "ESP-ROM boot text\n<<START>>\n".toByteArray() + "\n<<START>> 1a2b3c4d\n".toByteArray() + rest
        assertArrayEquals(rest, s.feed(data, "1a2b3c4d"))
    }

    @Test
    fun markerOfAnotherNonceIsPassedOver() {
        val s = MarkerScanner()
        assertNull(s.feed("\n<<START>> deadbeef\nxxxx".toByteArray(), "1a2b3c4d"))
        assertNotNull(s.feed("\n<<START>> 1a2b3c4d\r\n".toByteArray(), "1a2b3c4d"))
    }

    @Test
    fun markerSplitAcrossReads() {
        val s = MarkerScanner()
        val whole = "garbage\n<<START>> 1a2b3c4d\nAB".toByteArray()
        for (cut in 1 until whole.size - 2) {
            val sc = MarkerScanner()
            val first = sc.feed(whole.copyOfRange(0, cut), "1a2b3c4d")
            val got = first ?: sc.feed(whole.copyOfRange(cut, whole.size), "1a2b3c4d")
            assertNotNull("cut at $cut", got)
        }
        assertNull(s.feed("<<START>> 1a2b".toByteArray(), "1a2b3c4d"))
    }

    @Test
    fun framerCutsRecords() {
        val f = PcapFramer(127)
        val r1 = record(10, 5, ByteArray(30) { it.toByte() })
        val r2 = record(11, 6, ByteArray(100) { 7 })
        val data = globalHeader(127) + r1 + r2
        // byte by byte, as reads may split anything anywhere
        val got = mutableListOf<PcapRecord>()
        for (b in data) got += f.feed(byteArrayOf(b))
        assertNull(f.syncLost)
        assertEquals(2, got.size)
        assertEquals(10L, got[0].tsSec)
        assertEquals(100, got[1].payload.size)
    }

    @Test
    fun framerRefusesAnotherLinktype() {
        val f = PcapFramer(256)
        f.feed(globalHeader(127))
        assertEquals("the board sends link type 127, not 256", f.syncLost)
        assertEquals(false, f.rightLinktype)
    }

    @Test
    fun framerNoticesARestartedStream() {
        val f = PcapFramer(127)
        f.feed(globalHeader(127) + record(1, 1, ByteArray(20)))
        f.feed("\n<<START>>\n".toByteArray() + globalHeader(127))
        assertEquals("the board restarted the stream", f.syncLost)
    }

    @Test
    fun framerNoticesADamagedRecord() {
        val f = PcapFramer(127)
        val bad = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN).putInt(1).putInt(2_000_000).putInt(10).putInt(10).array()
        f.feed(globalHeader(127) + bad)
        assertEquals("damaged PCAP record", f.syncLost)
    }

    @Test
    fun wholeHandshakeAsTheBoardAnswers() {
        val s = MarkerScanner()
        val f = PcapFramer(127)
        val rec = record(1790000000, 123456, ByteArray(60) { 0x42 })
        val boot = stream(null, 127, record(1, 1, ByteArray(40)))  // the stream from boot, before our START
        val answer = stream("0badc0de", 127, rec)
        val rest = s.feed(boot + answer, "0badc0de")
        assertNotNull(rest)
        val recs = f.feed(rest!!)
        assertNull(f.syncLost)
        assertEquals(1, recs.size)
        assertEquals(1790000000L, recs[0].tsSec)
        assertTrue(!f.needGlobalHeader)
    }

    @Test
    fun channelSpecs() {
        assertEquals(listOf(1, 6, 11), Channels.parseSpec("1,6,11", Radio.WIFI))
        assertEquals(listOf(36, 40, 44, 48, 52, 56, 60, 64), Channels.parseSpec("36-64", Radio.WIFI))
        assertEquals(listOf(6, 1, 11), Channels.parseSpec("6,1,6,11", Radio.WIFI))
        assertEquals((11..26).toList(), Channels.parseSpec("1-177", Radio.ZIGBEE))
        assertEquals("1,6,11,36-44", Channels.formatSpec(listOf(1, 6, 11, 36, 40, 44), Radio.WIFI))
        assertEquals("1-177", Channels.formatSpec(Channels.all(Radio.WIFI), Radio.WIFI))
        assertEquals(42, Channels.all(Radio.WIFI).size)
    }
}
