package io.github.oshrialmog.kismetremote.esp

import android.content.ContextWrapper
import android.hardware.usb.FakeUsb
import android.hardware.usb.SimulatedBoard
import io.github.oshrialmog.kismetremote.EspConfig
import io.github.oshrialmog.kismetremote.source.EspSource
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Collections

/**
 * The 802.11bd (NGV) detector, as board.py and the C helper drive it: the START line, byte for
 * byte what board.py's _send_start() writes (the expected lines were made with it, its nonce and
 * clocks fixed: tests/test_board.py's ngv tests do the same), the answer in the marker, the
 * restart signature with it, the stats records (a status, never a packet) and the statuses in
 * board.py's words. No NGV= on another radio, nor on a board the flasher found to be an S3.
 */
class NgvTest {

    private val mac = "02:00:00:00:44:02"
    private val t = 1790000000123456L
    private val nonce = "1a2b3c4d"

    private fun hexBytes(s: String) = s.chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    private fun globalHeader(linktype: Int): ByteArray =
        ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(0xA1B2C3D4.toInt()).putShort(2).putShort(4).putInt(0).putInt(0).putInt(65535).putInt(linktype).array()

    private fun record(payload: ByteArray): ByteArray =
        ByteBuffer.allocate(16 + payload.size).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(1790000000).putInt(7).putInt(payload.size).putInt(payload.size).put(payload).array()

    /**
     * A stats record, as tests/test_board.py's ngv_stats_rec(2, (7, 6, 1, 3, 2, 1, 0, 0)) makes it
     * (mode ALL, uptime 123456 ms, L-SIG LENGTH 144).
     */
    private val stats = hexBytes(
        "000050006e00001040000c17404180801e003c0002e5c500030000000102000040e20100070000000600000001000000" +
            "0300000002000000010000000000000000000000010b010290008c007f000000",
    )
    private val statsText = "x: NGV detector all: the board heard 7 frames with errors (1 metadata only, 3 at 3 Mb/s), passed on 2, " +
        "dropped 1 over the rate limit and 0 for a full buffer"

    // --- the START line ---

    @Test fun startLineAsBoardPySendsIt() {
        assertEquals(
            "CHANNELS 180\nDWELL 250\nSTART 1790000000123456 1a2b3c4d NGV=CAND\n",
            BoardLink.startCommand(listOf(180), Radio.ITS, 250, t, nonce, NgvMode.CAND),
        )
        assertEquals(
            "CHANNELS 172-176,180\nDWELL 250\nSTART 1790000000123456 1a2b3c4d NGV=ALL\n",
            BoardLink.startCommand(listOf(172, 174, 176, 180), Radio.ITS, 250, t, nonce, NgvMode.ALL),
        )
        // Off: START as it always was
        assertEquals(
            "CHANNELS 180\nDWELL 250\nSTART 1790000000123456 1a2b3c4d\n",
            BoardLink.startCommand(listOf(180), Radio.ITS, 250, t, nonce, NgvMode.OFF),
        )
    }

    /** board.py ignores ngv= on the other radios: their START has no NGV= whatever the setting. */
    @Test fun noNgvOnAnotherRadio() {
        assertEquals(
            "CHANNELS 1,6,11\nDWELL 250\nSTART 1790000000123456 1a2b3c4d\n",
            BoardLink.startCommand(listOf(1, 6, 11), Radio.WIFI, 250, t, nonce, NgvMode.CAND),
        )
        assertEquals(
            "CHANNELS 15\nDWELL 250\nSTART 1790000000123456 1a2b3c4d\n",
            BoardLink.startCommand(listOf(15), Radio.ZIGBEE, 250, t, nonce, NgvMode.ALL),
        )
        assertEquals(
            "CHANNELS 37\nDWELL 250\nSTART 1790000000123456 1a2b3c4d\n",
            BoardLink.startCommand(listOf(37), Radio.BTLE, 250, t, nonce, NgvMode.CAND),
        )
        for (radio in Radio.entries) {
            for (mode in NgvMode.entries) {
                assertEquals("$radio $mode", if (radio == Radio.ITS) mode else NgvMode.OFF, NgvMode.forBoard(radio, mode))
            }
        }
    }

    /** A board the flasher found to be an ESP32-S3 has no V2X: never asked, whatever its setting. */
    @Test fun noNgvOnAKnownS3() {
        for (mode in NgvMode.entries) assertEquals(NgvMode.OFF, NgvMode.forBoard(Radio.ITS, mode, knownS3 = true))
        val ctx = ContextWrapper(null)
        val s3 = EspSource(ctx, "AA:BB:CC:DD:EE:FF", EspConfig(Radio.ITS, ngv = NgvMode.CAND), "s10", false, knownS3 = true)
        assertEquals(NgvMode.OFF, s3.ngv)
        assertEquals("esp32c5its-AABBCCDDEEFF:name=s10-eeff,mode=its", s3.definition)
        s3.shutdown()
        val c5 = EspSource(ctx, "AA:BB:CC:DD:EE:FF", EspConfig(Radio.ITS, ngv = NgvMode.CAND), "s10", false)
        assertEquals(NgvMode.CAND, c5.ngv)
        assertEquals("esp32c5its-AABBCCDDEEFF:name=s10-eeff,mode=its,ngv=on", c5.definition)
        c5.shutdown()
        val all = EspSource(ctx, "AA:BB:CC:DD:EE:FF", EspConfig(Radio.ITS, ngv = NgvMode.ALL), "s10", false)
        assertEquals("esp32c5its-AABBCCDDEEFF:name=s10-eeff,mode=its,ngv=all", all.definition)
        all.shutdown()
        // kept, and of no effect, on Wi-Fi
        val wifi = EspSource(ctx, "AA:BB:CC:DD:EE:FF", EspConfig(Radio.WIFI, ngv = NgvMode.ALL), "s10", false)
        assertEquals(NgvMode.OFF, wifi.ngv)
        assertEquals("esp32c5-AABBCCDDEEFF:name=s10-eeff,mode=wifi", wifi.definition)
        wifi.shutdown()
    }

    @Test fun settingStoredAsTheHelpersWord() {
        assertEquals(listOf("off", "on", "all"), NgvMode.entries.map { it.key })
        for (mode in NgvMode.entries) {
            val c = EspConfig(Radio.ITS, channels = "180", name = "s10-v2x", ngv = mode)
            assertEquals(mode.key, c.toJson().getString("ngv"))
            assertEquals(c, EspConfig.fromJson(JSONObject(c.toJson().toString())))
        }
        // stored before the detector, or a word it does not know: off
        assertEquals(NgvMode.OFF, EspConfig.fromJson(JSONObject("""{"radio":"its","channels":"180"}""")).ngv)
        assertEquals(NgvMode.OFF, EspConfig.fromJson(JSONObject("""{"radio":"its","ngv":"maybe"}""")).ngv)
        assertEquals(NgvMode.OFF, EspConfig().ngv)
    }

    // --- the answer ---

    private fun marker(word: String?) = "\n<<START>> deadbeef${word?.let { " NGV=$it" } ?: ""}\n".toByteArray()

    @Test fun theAnswerInTheMarker() {
        val rec = record(ByteArray(40) { 0x42 })
        for (word in listOf("CAND", "ALL", "OFF", "NO", null)) {
            val whole = "boot text\n".toByteArray() + marker(word) + globalHeader(147) + rec
            for (chunk in 1..whole.size) {
                val s = MarkerScanner()
                var rest: ByteArray? = null
                var off = 0
                while (rest == null && off < whole.size) {
                    rest = s.feed(whole.copyOfRange(off, minOf(whole.size, off + chunk)), "deadbeef")
                    off += chunk
                }
                assertNotNull("$word at chunk $chunk", rest)
                assertEquals("$word at chunk $chunk", word, s.ngvAnswer)
                val f = PcapFramer(147)
                val recs = f.feed(rest!! + whole.copyOfRange(off, whole.size))
                assertNull(f.syncLost)
                assertEquals(1, recs.size)
            }
        }
        // \r\n too
        val s = MarkerScanner()
        assertNotNull(s.feed("\n<<START>> deadbeef NGV=ALL\r\n".toByteArray(), "deadbeef"))
        assertEquals("ALL", s.ngvAnswer)
    }

    @Test fun anotherWordMakesItNoMarker() {
        for (bad in listOf(" NGV=MAYBE", " NGV=CANDX", " NGV=", " NGV=cand", " NGVX=ALL", " XYZ", " NGV=ALL extra", "  NGV=ALL")) {
            val s = MarkerScanner()
            assertNull(bad, s.feed("\n<<START>> deadbeef$bad\n".toByteArray() + globalHeader(147), "deadbeef"))
        }
    }

    /** The restart signature, with the answer: tests/test_board.py's cases, and every prefix of one. */
    @Test fun restartSignatureWithTheAnswer() {
        fun sig(text: String): Int = ByteQueue().apply { append(text.toByteArray(Charsets.ISO_8859_1)) }.let { signatureAt(it, 0) }
        val magic = String(byteArrayOf(0xD4.toByte(), 0xC3.toByte(), 0xB2.toByte(), 0xA1.toByte(), 2, 0, 4, 0), Charsets.ISO_8859_1)
        val cases = listOf(
            "<<START>> ab12 NGV=CAND\n" to 1, "<<START>> ab12 NGV=ALL\r\n" to 1, "<<START>> ab12 NGV=OFF\n" to 1,
            "<<START>> ab12 NGV=NO\n" to 1, "<<START>> ab12\n" to 1, "<<START>>\n" to 1,
            "<<START>> ab12 NGV=MAYBE\n" to 0, "<<START>> ab12 NGV=AL\n" to 0, "<<START>> ab12 NGVALL\n" to 0,
            "<<START>> ab12 NGV=ALL " to 0, "<<START>> ab12 NGV=AL" to -1, "<<START>> ab12 NG" to -1,
            "<<START>> ab12 NGV=CAND" to -1,
        )
        for ((text, want) in cases) assertEquals(text, want, sig(if (want == 1) text + magic else text))
        val whole = "<<START>> ab12 NGV=CAND\r\n$magic"
        for (n in 1 until whole.length) assertEquals("prefix $n", -1, sig(whole.substring(0, n)))
        assertEquals(1, sig(whole))
    }

    /** A board that resets mid-record, its marker with " NGV=CAND": the framer finds the restart. */
    @Test fun aResetMidRecordWithTheAnswer() {
        val f = PcapFramer(147)
        val r1 = record(ByteArray(30) { 1 })
        val cut = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN).putInt(1700000003).putInt(5).putInt(600).putInt(600).array() +
            "0123456789".repeat(4).toByteArray()
        var after = ByteArray(0)
        repeat(20) { after += record(ByteArray(20)) }  // more than the cut record's 600 bytes
        f.feed(globalHeader(147) + r1 + cut + marker("CAND") + globalHeader(147) + after)
        assertEquals("damaged PCAP record", f.syncLost)
        val s = MarkerScanner()
        val rest = s.feed(f.resync(), "deadbeef")
        assertNotNull(rest)
        assertEquals("CAND", s.ngvAnswer)
    }

    // --- the stats records ---

    @Test fun statsRecord() {
        val st = NgvStats.parse(stats)
        assertEquals(NgvStats(2, 123456, 7, 6, 1, 3, 2, 1, 0, 0), st)
        assertEquals(statsText, st!!.text("x"))
        assertTrue(st.copy(mode = 1).text("x").startsWith("x: NGV detector on: the board heard 7"))
        // the frequency is free
        val other = stats.copyOf().also { it[10] = 0x16 }
        assertNotNull(NgvStats.parse(other))
        // any other fixed byte, or length, is no stats record
        for (i in listOf(0, 2, 4, 8, 12, 16, 20, 24, 28)) {
            assertNull("byte $i", NgvStats.parse(stats.copyOf().also { it[i] = (it[i] + 1).toByte() }))
        }
        assertNull(NgvStats.parse(stats.copyOf(79)))
        assertNull(NgvStats.parse(ByteArray(80)))
    }

    // --- through a board's thread ---

    private fun waitFor(what: String, ms: Long = 10_000, cond: () -> Boolean) {
        val end = System.currentTimeMillis() + ms
        while (!cond()) {
            if (System.currentTimeMillis() > end) throw AssertionError("timed out waiting for $what")
            Thread.sleep(5)
        }
    }

    private class Run(val link: BoardLink, val statuses: MutableList<String>, val payloads: MutableList<ByteArray>)

    private fun run(board: SimulatedBoard, radio: Radio, ngv: NgvMode, body: (Run) -> Unit) {
        val usb = FakeUsb()
        usb.plug("/dev/bus/usb/001/009", mac, board)
        val statuses: MutableList<String> = Collections.synchronizedList(mutableListOf())
        val payloads: MutableList<ByteArray> = Collections.synchronizedList(mutableListOf())
        val link = BoardLink(usb.context, mac, radio, listOf(radio.initialChannel), 250, "x", { payloads += it.payload }, { s, k -> statuses += "$k: $s" }, ngv)
        link.start()
        try {
            body(Run(link, statuses, payloads))
        } finally {
            link.shutdown()
            link.join(5000)
            assertFalse(link.isAlive)
        }
    }

    private fun SimulatedBoard.starts() = heard().filter { it.text.startsWith("START ") }.map { it.text }

    @Test fun aV2xBoardWithTheDetector() {
        val board = SimulatedBoard(hasIts = true, mode = "ITS", ngvStats = stats)
        run(board, Radio.ITS, NgvMode.CAND) { r ->
            waitFor("packets") { r.link.capturing && r.payloads.size >= 5 }
            assertTrue(board.starts().toString(), board.starts().all { Regex("START \\d+ [0-9a-f]{8} NGV=CAND").matches(it) })
            assertEquals(listOf("CAND"), board.ngvAnswers.distinct())
            assertEquals("CAND", r.link.ngvAnswer)
            assertTrue(r.statuses.toString(), "capturing: x capturing (its, NGV detector on)" in r.statuses)
            // the stats record is said, and no packet
            assertEquals(listOf("ngv-stats: $statsText"), r.statuses.filter { it.startsWith("ngv") })
            assertFalse(r.payloads.any { it.size == NgvStats.LEN && NgvStats.parse(it) != null })
            assertEquals(r.link.packets, r.payloads.size.toLong())
            assertEquals(3L, r.link.ngvStats?.candidates)
        }
        val all = SimulatedBoard(hasIts = true, mode = "ITS")
        run(all, Radio.ITS, NgvMode.ALL) { r ->
            waitFor("capturing") { r.link.capturing }
            assertTrue(all.starts().all { it.endsWith(" NGV=ALL") })
            assertTrue(r.statuses.toString(), "capturing: x capturing (its, NGV detector all)" in r.statuses)
        }
        val off = SimulatedBoard(hasIts = true, mode = "ITS")
        run(off, Radio.ITS, NgvMode.OFF) { r ->
            waitFor("capturing") { r.link.capturing }
            assertTrue(off.starts().toString(), off.starts().none { "NGV" in it })
            assertTrue(off.ngvAnswers.isEmpty())
            assertEquals("x capturing (its)", r.link.lastStatus)
        }
    }

    /**
     * A stats status after the stream's first goes when it changed, and at most once a minute;
     * a new stream's first is said again (test_board.py's pacing cases).
     */
    @Test fun statsPacing() {
        val statuses = mutableListOf<String>()
        val link = BoardLink(FakeUsb().context, mac, Radio.ITS, listOf(180), 250, "x", {}, { s, k -> statuses += "$k: $s" }, NgvMode.CAND)
        var now = 1_000_000L
        link.clockMs = { now }
        val say = BoardLink::class.java.getDeclaredMethod("ngvStatsStatus", NgvStats::class.java).apply { isAccessible = true }
        val said = BoardLink::class.java.getDeclaredField("ngvStatsSaid").apply { isAccessible = true }
        val c1 = NgvStats.parse(stats)!!
        val c2 = c1.copy(seen = 14)
        say.invoke(link, c1)
        say.invoke(link, c1)
        now += 30_000
        say.invoke(link, c2)  // changed, within 60 s
        assertEquals(listOf("ngv-stats: $statsText"), statuses)
        now += 31_000
        say.invoke(link, c2)  // changed, 61 s on
        now += 61_000
        say.invoke(link, c2)  // the same, 61 s on
        assertEquals(listOf("ngv-stats: $statsText", "ngv-stats: " + statsText.replace("heard 7", "heard 14")), statuses)
        assertEquals(14L, link.ngvStats?.seen)
        said.set(link, null)  // a new stream
        say.invoke(link, c2)
        assertEquals(3, statuses.size)
    }

    /** Firmware from before the detector answers a plain marker: the capture goes on, said once. */
    @Test fun firmwareWithoutTheDetector() {
        val board = SimulatedBoard(hasIts = true, mode = "ITS", hasNgv = false)
        run(board, Radio.ITS, NgvMode.CAND) { r ->
            waitFor("capturing") { r.link.capturing && r.payloads.size >= 3 }
            board.panic()
            waitFor("capturing again") { r.link.syncLosses >= 1 && r.link.capturing }
            assertEquals(
                listOf(
                    "ngv: x: the board's firmware has no NGV (802.11bd) detector, so ngv=on does nothing: flash the current sniffer firmware",
                ),
                r.statuses.filter { it.startsWith("ngv") },
            )
            assertTrue(r.statuses.toString(), "capturing: x capturing (its)" in r.statuses)
        }
    }

    /**
     * A board without V2X (an ESP32-S3, or firmware before the mode) left on Wi-Fi: it ignores MODE
     * ITS and answers in 127. A known S3's source never asks for the detector.
     */
    @Test fun anS3NeverAsked() {
        val board = SimulatedBoard(hasIts = false, mode = "WIFI")
        val ngv = EspSource(ContextWrapper(null), mac, EspConfig(Radio.ITS, ngv = NgvMode.ALL), "s10", false, knownS3 = true)
            .also { it.shutdown() }.ngv
        run(board, Radio.ITS, ngv) { r ->
            waitFor("two answers") { board.starts().size >= 2 && r.link.syncLosses >= 2 }
            assertTrue(board.starts().toString(), board.starts().none { "NGV" in it })
            assertFalse(r.link.capturing)
        }
    }

    /** A Wi-Fi link sends no NGV= whatever it is given. */
    @Test fun aWifiLinkNeverAsks() {
        val board = SimulatedBoard(hasIts = true, mode = "WIFI")
        run(board, Radio.WIFI, NgvMode.ALL) { r ->
            waitFor("capturing") { r.link.capturing }
            assertEquals(NgvMode.OFF, r.link.ngv)
            assertTrue(board.starts().toString(), board.starts().none { "NGV" in it })
            assertEquals("x capturing (wifi)", r.link.lastStatus)
        }
    }

    @Test fun refusedIsSaidOnce() {
        // The answer forced, as test_board.py does: judged only on the V2X link type, so a refusal
        // there is firmware other than the current one
        val usb = FakeUsb()
        val statuses = mutableListOf<String>()
        val answer = BoardLink::class.java.getDeclaredField("ngvAnswer").apply { isAccessible = true }
        val judge = BoardLink::class.java.getDeclaredMethod("capturingStatus").apply { isAccessible = true }
        for (first in listOf("NO", "OFF")) {
            statuses.clear()
            val l = BoardLink(usb.context, mac, Radio.ITS, listOf(180), 250, "x", {}, { s, k -> statuses += "$k: $s" }, NgvMode.CAND)
            for (a in listOf(first, if (first == "OFF") "NO" else "OFF")) {
                answer.set(l, a)
                judge.invoke(l)
            }
            assertEquals(
                listOf(
                    "ngv: x: the board refused the NGV detector (NGV=$first) although it is on its ITS-G5 radio: see its UART0 log, " +
                        "or flash the current sniffer firmware",
                ),
                statuses.filter { it.startsWith("ngv") },
            )
        }
    }
}
