package io.github.oshrialmog.kismetremote.source

import io.github.oshrialmog.kismetremote.kismet.KismetV3
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.util.Collections

/**
 * Recordings through the app's framework to the records Kismet gets, on the PC builds of the
 * native parts (native/test/run-native-tests.sh leaves them, and the recordings, in
 * native/build/host; Gradle passes that as kr.hostdir). Skipped without them.
 *
 * - Radiosondes: 30 s of the RS repository's RS41 recording, placed in a 2.4 MS/s stream (iqmix), played
 *   twice (FileFeed, as fast as kr-sonde reads) to kr-sonde, which SondeRunner runs as the app does
 *   (the decoder-process framework), its lines through SondeAdapter into Kismet's frames: the same
 *   frames and serials as rs41mod alone on the recording. Then the same as the app's own playback
 *   plays it: through the native I/Q writer built for the PC, at the sample rate.
 * - VDL2 and ACARS: dumpvdl2's and acarsdec's own test recordings as the dongle's 8-bit I/Q
 *   (airband_iq), played to the PC builds of the app's dumpvdl2 and acarsdec (programs/CMakeLists.txt)
 *   with the app's command lines, through Vdl2Adapter and AcarsAdapter into Kismet's frames: a
 *   record for every frame with an aircraft, each within its contract, and no message text.
 * - UAT: dump978's sample data, its frames as dump978 prints them, through the app's UAT frame
 *   decoder (uat.c, built as a program for the PC: uat_test -t) and UatAdapter into Kismet's
 *   frames: one uat978 record a downlink message. As I/Q too (the dongle's 256 KiB buffers),
 *   through uat.c's demodulator, only when run-native-tests.sh was given a UAT synthesiser
 *   (UAT_SYNTH): no UAT signal generator is in the repository. In the app the decoder runs in its
 *   own process (JNI: FilePump, nativeUatFeed, the poller), which this does not run.
 * - FLARM band: the packet fixtures (native/test/flarm-packets.txt: test identities near 0N 0E)
 *   through the app's FLARM-band decoder code (flarm.c, built as flarm_test, as the app is built:
 *   no OGN LDPC), FlarmAdapter and Kismet's frames: the records the fixtures expect, each of the
 *   JSON type its protocol names, none of a packet that must be withheld, and no OGN.
 * - HFDL: a recording given to run-native-tests.sh (HFDL_TEST_IQ: none is in the repository),
 *   played (FileFeed) to dumphfdl built for the PC, with the command the app gives it, its lines
 *   through HfdlAdapter into Kismet's frames: every PDU decoded, every record in the contract,
 *   none with message text.
 * - Inmarsat Aero: a minute of JAERO's Aero-H recording placed in a 1.536 MS/s stream (aeromix) on
 *   a channel of the plan, played (FileFeed, as fast as kr-aero reads) to kr-aero, which AeroRunner
 *   runs as the app does, its lines through AeroAdapter into Kismet's frames: one "satcom" record
 *   for each message kr-aero printed run alone on it, each of the contract, none with text.
 */
class EndToEndTest {
    private val host: File? = System.getProperty("kr.hostdir")?.let { File(it) }?.takeIf { File(it, "bin").isDirectory }

    /** The JSON of each JSON record Kismet would get, by its type */
    private fun kismetJson(frame: ByteArray): Pair<String, JSONObject> {
        val j = KismetV3.decode(frame)[KismetV3.DATAREPORT_FIELD_JSONBLOCK] as Map<*, *>
        return (j[1L] as String) to JSONObject(j[4L] as String)
    }

    private fun waitFor(d: DecoderProcess, seconds: Int) {
        val until = System.currentTimeMillis() + seconds * 1000L
        while (d.alive && System.currentTimeMillis() < until) Thread.sleep(50)
    }

    @Test fun radiosondesFromARecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val bin = File(host, "bin")
        val rec = File(host, "fixtures/sonde_rs41.cu8")
        val ref = File(host, "fixtures/sonde_rs41.ref")
        assumeTrue(rec.isFile && ref.isFile)
        val want = ref.readLines().filter { it.startsWith("{") }.map { JSONObject(it) }.map { it.getString("id") to it.getLong("frame") }.toSet()
        assertTrue(want.isNotEmpty())

        val got = Collections.synchronizedList(mutableListOf<Pair<String, JSONObject>>())
        val tunes = Collections.synchronizedList(mutableListOf<Long>())
        val adapter = SondeAdapter(rfsensor = true)
        val feed = FileFeed(rec, 4_800_000, paced = false, loops = 2)
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        // as RtlSource.openSondes runs it for a recording: one window
        val r = SondeRunner(
            "e2e", File(bin, "libkrsonde.so").path, bin.path, 2_400_000, listOf(404_500_000L), listOf("--nodrop"), feed, adapter,
        ) { out ->
            when (out) {
                is SondeAdapter.Record -> got += kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), out.jsonType, 1790000000, 0, out.json))
                is SondeAdapter.Tune -> tunes += out.hz
                else -> {}
            }
        }
        r.start()
        assertEquals("404500000", r.process.lastCommand.let { it[it.indexOf("--center") + 1] })
        val d = r.process
        waitFor(d, 240)
        Thread.sleep(200)
        val sondes = got.filter { it.first == "RADIOSONDE" }.map { it.second }
        val pairs = sondes.map { it.getString("serial") to it.getLong("frame") }.toSet()
        assertEquals(want, pairs)
        for (r in sondes) {
            assertEquals("RS41", r.getString("type"))
            assertEquals("rs41mod", r.getString("decoder"))
            assertTrue(Math.abs(r.getLong("freq_hz") - 404_050_000) < 5000)
            for (k in r.keys()) assertTrue(k, k in SondeAdapter.FIELDS)
        }
        // the interim RFSENSOR record, one with each
        assertEquals(sondes.size, got.count { it.first == "RTL433" })
        assertTrue(tunes.isEmpty())  // one window: nowhere else to go
        assertEquals(2 * rec.length(), feed.stats()[0])
        d.stop()
    }

    /**
     * The same recording as the app plays it on the phone (RtlSource.openSondes): through the
     * native I/Q writer (IqReader.openFile, built for the PC: native/test/jni_host.c), its pipe
     * and redirect, at the sample rate, to kr-sonde under SondeRunner. Real time: about 35 s, for
     * the recording's first frames come again on its second play. kr-sonde keeps up: nothing is
     * dropped, and its frames are rs41mod's own.
     */
    @Test fun radiosondesThroughTheAppsPlayback() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val jni = (System.getProperty("java.library.path") ?: "").split(File.pathSeparator).any { File(it, "libkrnative.so").isFile }
        assumeTrue("no PC build of the native I/Q writer", jni)
        val bin = File(host, "bin")
        val rec = File(host, "fixtures/sonde_rs41.cu8")
        val ref = File(host, "fixtures/sonde_rs41.ref")
        assumeTrue(rec.isFile && ref.isFile)
        val want = ref.readLines().filter { it.startsWith("{") }.map { JSONObject(it) }.map { it.getString("id") to it.getLong("frame") }.toSet()
        val got = Collections.synchronizedSet(mutableSetOf<Pair<String, Long>>())
        val other = Collections.synchronizedList(mutableListOf<String>())
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val feed = DongleFeed(io.github.oshrialmog.kismetremote.rtl.IqReader.openFile(rec.path, 2_400_000), "the recording ${rec.name}")
        try {
            val r = SondeRunner(
                "e2e", File(bin, "libkrsonde.so").path, bin.path, 2_400_000, listOf(404_500_000L),
                RtlSource.sondeOptions(listOf("--dwell", "2", "--detect", "2", "--nodrop")), feed, SondeAdapter(),
            ) { out ->
                when (out) {
                    is SondeAdapter.Record -> {
                        val (type, j) = kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), out.jsonType, 1790000000, 0, out.json))
                        if (type == "RADIOSONDE") got += j.getString("serial") to j.getLong("frame") else other += type
                    }
                    is SondeAdapter.Tune -> other += "tune ${out.hz}"
                    else -> {}
                }
            }
            assertFalse("--nodrop never reaches kr-sonde in the app", "--nodrop" in r.command())
            r.start()
            assertFalse("the redirect works on a PC", feed.pumped)
            val until = System.currentTimeMillis() + 50_000
            while (!got.containsAll(want) && System.currentTimeMillis() < until) Thread.sleep(200)
            val st = feed.stats()
            r.stop()
            assertEquals(want, got.toSet())
            assertEquals(emptyList<String>(), other.toList())  // no RFSENSOR records unasked, no retunes
            assertEquals("kr-sonde kept up with the playback", 0L, st[2])
        } finally {
            feed.close()
        }
    }

    @Test fun aeroFromARecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val bin = File(host, "bin")
        val rec = File(host, "fixtures/aero.cu8")
        val alone = File(host, "fixtures/aero.kr")
        assumeTrue(rec.isFile && alone.isFile && File(bin, "libkraero.so").canExecute())
        fun key(address: String, kind: String, reg: String, label: String, bi: String) = listOf(address, kind, reg, label, bi).joinToString(" ")
        val want = alone.readLines().map { JSONObject(it) }.filter { it.optString("kr") == "msg" }
            .map { key(it.getString("aes"), it.getString("kind"), it.optString("reg"), it.optString("label"), it.optString("bi")) }.sorted()
        assertTrue(want.isNotEmpty())
        val got = Collections.synchronizedList(mutableListOf<Pair<String, JSONObject>>())
        val problems = Collections.synchronizedList(mutableListOf<String>())
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val feed = FileFeed(rec, 3_072_000, paced = false, loops = 1)
        // as RtlSource.openAero runs it: the dongle's rate and centre, the card's options
        val r = AeroRunner("e2e", File(bin, "libkraero.so").path, 1_536_000, 1_545_600_000L, AeroRunner.aeroOptions(listOf("-T")), feed, AeroAdapter()) { out ->
            when (out) {
                is AeroAdapter.Record -> got += kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), AeroAdapter.JSON_TYPE, 1790000000, 0, out.json))
                is AeroAdapter.Problem -> problems += out.text
                else -> {}
            }
        }
        r.start()
        waitFor(r.process, 240)
        Thread.sleep(200)
        assertEquals(emptyList<String>(), problems.toList())
        assertTrue(got.all { it.first == "satcom" })
        val records = got.map { it.second }
        for (j in records) {
            assertEquals(null, AeroAdapter.problem(j.toString()))
            assertEquals(1546005L, j.getLong("freq_khz"))
            assertEquals(10500, j.getInt("bps"))
        }
        assertEquals(want, records.map { key(it.getString("address"), it.getString("kind"), it.optString("registration"), it.optString("label"), it.optString("block_id")) }.sorted())
        assertEquals(rec.length(), feed.stats()[0])
        r.stop()
    }

    @Test fun uatFromFrames() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val frames = File(host, "fixtures/uat_frames.txt")
        val expected = File(host, "fixtures/uat_frames.expected")
        assumeTrue(frames.isFile && expected.isFile)
        val got = Collections.synchronizedList(mutableListOf<Pair<String, JSONObject>>())
        val rejected = Collections.synchronizedList(mutableListOf<String>())
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        // its standard error is one line of counts at the end: read after
        val p = ProcessBuilder(File(host, "bin/uat_test").path, "-t", frames.path).start()
        p.inputStream.bufferedReader().forEachLine { line: String ->
            val r = UatAdapter.record(line)
            if (r == null) rejected += line else got += kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), UatAdapter.JSON_TYPE, 1790000000, 0, r))
        }
        p.errorStream.readBytes()
        assertEquals(0, p.waitFor())
        assertEquals(emptyList<String>(), rejected.toList())
        assertEquals(expected.readText().trim().toInt(), got.size)
        assertTrue(got.all { it.first == "uat978" })
        val addresses = got.map { it.second.getString("address") }.toSet()
        assertTrue("a66ef1" in addresses)
        assertTrue(got.any { it.second.has("lat") && it.second.has("callsign") })
    }

    @Test fun uatFromARecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val rec = File(host, "fixtures/uat.cu8")
        val expected = File(host, "fixtures/uat.expected")
        assumeTrue(rec.isFile && expected.isFile)
        val got = Collections.synchronizedList(mutableListOf<Pair<String, JSONObject>>())
        val rejected = Collections.synchronizedList(mutableListOf<String>())
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val feed = FileFeed(rec, 2L * 2_083_334, paced = false, loops = 1)
        val d = DecoderProcess("e2e uat", listOf(File(host, "bin/uat_test").path, "-"), feed) { line ->
            val r = UatAdapter.record(line)
            if (r == null) rejected += line else got += kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), UatAdapter.JSON_TYPE, 1790000000, 0, r))
        }
        d.start()
        waitFor(d, 60)
        Thread.sleep(200)
        assertEquals(emptyList<String>(), rejected.toList())
        assertEquals(expected.readText().trim().toInt(), got.size)
        assertTrue(got.all { it.first == "uat978" })
        val addresses = got.map { it.second.getString("address") }.toSet()
        assertTrue("a66ef1" in addresses)
        assertTrue(got.any { it.second.has("lat") && it.second.has("callsign") })
        d.stop()
    }

    /** The records Kismet would get of [rec] played to [mode]'s decoder, with the app's command line */
    private fun airband(mode: io.github.oshrialmog.kismetremote.rtl.RtlMode, rec: File, centre: Long, channels: List<Long>): Triple<List<JSONObject>, Int, List<String>> {
        val got = Collections.synchronizedList(mutableListOf<JSONObject>())
        val refused = Collections.synchronizedList(mutableListOf<String>())
        var skipped = 0
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val exe = File(host, "bin/" + RtlSource.airbandProgram(mode)).path
        val feed = FileFeed(rec, 2L * mode.sampleRate, paced = false, loops = 1)
        val d = DecoderProcess("e2e ${mode.tag}", RtlSource.airbandCommand(mode, exe, centre, channels), feed) { line ->
            when (val o = RtlSource.adaptAirband(mode, line, 1_797_163_200_000)) {
                is Datalink.Record -> {
                    val (type, j) = kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), o.jsonType, 1790000000, 0, o.json))
                    assertEquals(mode.jsonType, type)
                    got += j
                }
                is Datalink.Skipped -> skipped++
                is Datalink.Refused -> refused += o.why
            }
        }
        d.start()
        waitFor(d, 120)
        Thread.sleep(200)
        d.stop()
        return Triple(got.toList(), skipped, refused.toList())
    }

    @Test fun vdl2FromDumpvdl2sRecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val rec = File(host, "fixtures/vdl2_model.cu8")
        val lines = File(host, "fixtures/vdl2_model.jsonl")
        assumeTrue(rec.isFile && lines.isFile && File(host, "bin/libdumpvdl2.so").isFile)
        val mode = io.github.oshrialmog.kismetremote.rtl.RtlMode.VDL2
        // the recording is at its own centre: one channel there
        val (records, skipped, refused) = airband(mode, rec, 136_975_000, listOf(136_975_000L))
        assertEquals(emptyList<String>(), refused)
        val frames = lines.readLines().count { it.startsWith("{") }
        assertEquals(frames, records.size + skipped)
        assertTrue(records.isNotEmpty())
        for (r in records) {
            assertEquals(null, Vdl2Adapter.problem(r.toString()))
            assertEquals(136_975L, r.getLong("freq_khz"))
        }
        // the frames' content (a TAF and a METAR, X.25 data to the aircraft, which dumpvdl2's CI
        // looks for) is in its output, as octets, never in Kismet's records
        val content = lines.readLines().filter { it.startsWith("{") }.mapNotNull { Datalink.find(JSONObject(it), "unknown_proto")?.optJSONArray("data") }
            .map { a -> String(ByteArray(a.length()) { a.getInt(it).toByte() }, Charsets.US_ASCII) }
        assertTrue(content.any { it.contains("OVC005") } && content.any { it.contains("SLP135") })
        for (r in records) {
            for (banned in listOf("x25", "unknown_proto", "\"data\"", "TAF", "METAR", "OVC")) assertFalse(r.toString().contains(banned))
        }
    }

    @Test fun acarsFromAcarsdecsRecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val rec = File(host, "fixtures/acars_test.cu8")
        val lines = File(host, "fixtures/acars_test.jsonl")
        assumeTrue(rec.isFile && lines.isFile && File(host, "bin/libacarsdec.so").isFile)
        val mode = io.github.oshrialmog.kismetremote.rtl.RtlMode.ACARS
        // where run-native-tests.sh put the recording's four channels
        val channels = listOf(131_325_000L, 131_550_000L, 131_825_000L, 132_050_000L)
        val (records, skipped, refused) = airband(mode, rec, 131_687_500, channels)
        assertEquals(emptyList<String>(), refused)
        val messages = lines.readLines().count { it.startsWith("{") }
        assertEquals(messages, records.size + skipped)
        assertTrue(records.isNotEmpty())
        val texts = lines.readLines().filter { it.startsWith("{") }.mapNotNull { JSONObject(it).optString("text").takeIf { t -> t.length >= 8 } }
        assertTrue(texts.isNotEmpty())
        for (r in records) {
            assertEquals(null, AcarsAdapter.problem(r.toString()))
            assertTrue(r.getLong("freq_khz") * 1000 in channels)
            assertFalse(r.has("text"))
            for (t in texts) assertFalse(r.toString().contains(t))
        }
    }

    @Test fun flarmBandPacketsToKismet() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val fixtures = File(host, "fixtures/flarm-packets.txt")
        val expected = File(host, "fixtures/flarm-packets.noldpc.expected")
        val exe = File(host, "bin/flarm_test")
        assumeTrue(fixtures.isFile && expected.isFile && exe.canExecute())
        val err = File.createTempFile("flarm", ".err").apply { deleteOnExit() }
        val p = ProcessBuilder(exe.path, "-p", fixtures.path).redirectError(ProcessBuilder.Redirect.to(err)).start()
        val out = p.inputStream.bufferedReader().readLines()
        assertEquals(0, p.waitFor())
        assertEquals(expected.readLines(), out)
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val sent = mutableMapOf<String, Pair<String, JSONObject>>()
        for (line in out) {
            val name = line.substringBefore(' ')
            val rest = line.substringAfter(' ')
            if (!rest.startsWith("{")) continue
            val r = FlarmAdapter.record(rest)
            assertTrue("$name: ${FlarmAdapter.problem(rest)}", r != null)
            val type = RtlSource.jsonType(io.github.oshrialmog.kismetremote.rtl.RtlMode.FLARM, r!!)
            sent[name] = kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), type, 1790000000, 0, r))
        }
        assertEquals(12, sent.size)
        assertTrue(sent.values.all { (t, o) -> t == o.getString("protocol") && t in setOf("adsl", "flarm") })
        // what must never reach Kismet: NoTrack, FLARM other than V7, ADS-L other than Traffic or
        // with a reserved key or version, and any OGN from a build without the LDPC
        for (n in listOf("famp_notrack", "famp_v6", "famp_type1", "adsl_payload5", "adsl_key1", "adsl_version2", "ogn_glider", "ogn_encrypted", "ogn_topcodes")) {
            assertFalse(n, n in sent)
        }
        // FLARM: an identity, never a position
        assertTrue(sent.filterValues { it.first == "flarm" }.values.none { it.second.has("lat") })
        assertEquals(true, sent.getValue("famp_stealth").second.getBoolean("stealth"))
        assertEquals("icao", sent.getValue("adsl_icao").second.getString("address_type"))
        assertEquals(0.05, sent.getValue("adsl_icao").second.getDouble("lat"), 1e-4)
        assertFalse(sent.getValue("adsl_nofix").second.has("lat"))
    }

    @Test fun hfdlFromARecording() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val exe = File(host, "hfdl/libdumphfdl.so")
        val rec = File(host, "fixtures/hfdl.cu8")
        val expected = File(host, "fixtures/hfdl.expected")
        val tableFile = File(System.getProperty("kr.nativedir") ?: "../native", "third_party/dumphfdl/etc/systable.conf")
        assumeTrue("no HFDL recording (HFDL_TEST_IQ) or dumphfdl", exe.canExecute() && rec.isFile && expected.isFile && tableFile.isFile)
        val table = HfdlSystemTable.read(tableFile)
        val adapter = HfdlAdapter(table)
        val got = Collections.synchronizedList(mutableListOf<Pair<String, JSONObject>>())
        val seq = java.util.concurrent.atomic.AtomicLong(1)
        val feed = FileFeed(rec, 2L * 250_000, paced = false, loops = 1)
        val cmd = HfdlProgram.command(exe.path, 8_901_000, 250_000, tableFile.path, table.channels(8_901_000, 250_000))
        val d = DecoderProcess("e2e hfdl", cmd, feed) { line ->
            for (o in adapter.adapt(line)) {
                if (o is SondeAdapter.Record) got += kismetJson(KismetV3.jsonreport(seq.getAndIncrement(), o.jsonType, 1790000000, 0, o.json))
            }
        }
        d.start()
        waitFor(d, 120)
        Thread.sleep(200)
        assertEquals(expected.readText().trim().toLong(), adapter.pdus)
        assertTrue(got.isNotEmpty())
        for ((type, json) in got) {
            assertTrue(type == "hfdl" || type == "hfdl_gs")
            assertEquals(null, HfdlAdapter.problem(type, json))
            // never the ACARS text of the test signal, nor anything else of the message
            for (text in listOf("msg_text", "TEST TEXT", "MUST NOT FORWARD")) assertFalse(text, json.toString().contains(text))
        }
        d.stop()
    }

    /**
     * dumphfdl's check of the app's command (HfdlProgram.check, before the dongle is opened): the
     * app's command passes; a system table it cannot read, a channel outside the window and a
     * program that is not there are refused, with dumphfdl's reason.
     */
    @Test fun hfdlCheck() {
        assumeTrue("no PC build of the native parts (kr.hostdir)", host != null)
        val exe = File(host, "hfdl/libdumphfdl.so")
        val tableFile = File(System.getProperty("kr.nativedir") ?: "../native", "third_party/dumphfdl/etc/systable.conf")
        assumeTrue("no dumphfdl built for the PC", exe.canExecute() && tableFile.isFile)
        assertNull(HfdlProgram.check(HfdlProgram.command(exe.path, 8_901_000, 250_000, tableFile.path, listOf(8885, 8942))))
        val noTable = HfdlProgram.check(HfdlProgram.command(exe.path, 8_901_000, 250_000, "/nonexistent/systable.conf", listOf(8885)))!!
        assertTrue(noTable.rejected)
        assertTrue(noTable.why, noTable.why.contains("system table"))
        val far = HfdlProgram.check(HfdlProgram.command(exe.path, 8_901_000, 250_000, tableFile.path, listOf(13312)))!!
        assertTrue(far.rejected)
        assertTrue(far.why, far.why.contains("Maximum distance from the center frequency"))
        val none = HfdlProgram.check(HfdlProgram.command("/nonexistent/libdumphfdl.so", 8_901_000, 250_000, tableFile.path, listOf(8885)))!!
        assertTrue(none.rejected)
        assertTrue(none.why, none.why.startsWith("dumphfdl cannot be started"))
    }
}
